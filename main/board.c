#include "board.h"

#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "bsp/touch.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_io_expander.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_pm.h"
#include "sdkconfig.h"

static const char *TAG = "board";

#define BOOT_GPIO        GPIO_NUM_0
#define PWR_EXIO_PIN     IO_EXPANDER_PIN_NUM_4   /* AXP2101 PWRON key state, high while pressed */

/*
 * The 1.75C has no TCA9554 and no PCF85063. What the 1.75 puts on the
 * expander or on other pins, it wires to GPIOs: SYS_OUT (the PWR key, high
 * while pressed) to GPIO3, LCD reset to GPIO1, touch reset to GPIO2, I2S MCLK
 * to GPIO16. Everything else (I2C, QSPI, codec, AXP2101) is the same.
 */
#define C_PWR_GPIO       GPIO_NUM_3
#define C_LCD_RST_GPIO   GPIO_NUM_1
#define C_TP_RST_GPIO    GPIO_NUM_2
#define C_I2S_MCLK_GPIO  GPIO_NUM_16

#define TCA9554_ADDR     0x20
#define PCF85063_ADDR    0x51

#define AXP2101_ADDR     0x34
#define AXP_STATUS1      0x00   /* bit 3: battery present */
#define AXP_STATUS2      0x01   /* bits 6:5: 01 = charging */
#define AXP_GAUGE_CTRL   0x18   /* bit 3: fuel gauge on */
#define AXP_PWROFF_EN    0x22   /* bit 1: long press powers off; bit 0: 1 = restart instead */
#define AXP_IRQ_OFF_ON   0x27   /* bits 3:2: long-press off time 4/6/8/10 s */
#define AXP_BAT_DET      0x68   /* bit 0: battery detection on */
#define AXP_BAT_PERCENT  0xA4

static esp_io_expander_handle_t s_expander;
static bool s_board_c;           /* 1.75C wiring */
static bool s_pwr_gpio;          /* PWR read from C_PWR_GPIO rather than the expander */
static i2c_master_dev_handle_t s_axp;
static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_panel_io;
static esp_lcd_touch_handle_t s_touch;
static bool s_touch_asleep;      /* sent to sleep with the display; a reset wakes it */
static lv_display_t *s_disp;
static bool s_display_on = true;
#if CONFIG_PM_ENABLE
static bool s_pm_ok;
#endif

static esp_err_t axp_read(uint8_t reg, uint8_t *val)
{
    if (!s_axp) {
        return ESP_ERR_INVALID_STATE;
    }
    return i2c_master_transmit_receive(s_axp, &reg, 1, val, 1, 50);
}

static esp_err_t axp_write(uint8_t reg, uint8_t val)
{
    if (!s_axp) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_axp, buf, 2, 50);
}

static esp_err_t axp_update(uint8_t reg, uint8_t mask, uint8_t bits)
{
    uint8_t v;
    esp_err_t err = axp_read(reg, &v);
    if (err != ESP_OK) {
        return err;
    }
    uint8_t nv = (v & ~mask) | (bits & mask);
    return nv == v ? ESP_OK : axp_write(reg, nv);
}

/*
 * The AXP2101 is what turns the board off. A press shorter than its long-press
 * time only raises an interrupt (which nobody listens to), so short, double
 * and 1.2 s presses are safe. Holding PWR for CONFIG_TIMER_PWR_OFF_SECONDS
 * powers off; that is set here explicitly rather than trusting the factory.
 */
static void axp_setup(void)
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    const i2c_device_config_t dev = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP2101_ADDR,
        .scl_speed_hz = 400000,
    };
    if (!bus || i2c_master_bus_add_device(bus, &dev, &s_axp) != ESP_OK) {
        ESP_LOGW(TAG, "AXP2101 not reachable");
        s_axp = NULL;
        return;
    }
    uint8_t off_bits;
    switch (CONFIG_TIMER_PWR_OFF_SECONDS) {
    case 4: case 5: off_bits = 0; break;
    case 6: case 7: off_bits = 1; break;
    case 8: case 9: off_bits = 2; break;
    default: off_bits = 3; break;
    }
    esp_err_t err = axp_update(AXP_PWROFF_EN, 0x03, 0x02);           /* long press = power off */
    if (err == ESP_OK) {
        err = axp_update(AXP_IRQ_OFF_ON, 0x0C, (uint8_t)(off_bits << 2));
    }
    if (err == ESP_OK) {
        err = axp_update(AXP_GAUGE_CTRL, 0x08, 0x08);
    }
    if (err == ESP_OK) {
        err = axp_update(AXP_BAT_DET, 0x01, 0x01);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AXP2101 setup failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "AXP2101: hold PWR %d s to power off", CONFIG_TIMER_PWR_OFF_SECONDS);
    }
}

static void pm_set(bool display_on)
{
#if CONFIG_PM_ENABLE
    esp_pm_config_t cfg = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .light_sleep_enable = false,
    };
    if (!display_on) {
        /* Nothing but a 20 Hz button poll and a clock comparison runs now. */
        cfg.max_freq_mhz = 80;
        cfg.min_freq_mhz = 40;
#if CONFIG_TIMER_LIGHT_SLEEP
        cfg.light_sleep_enable = true;
#endif
    }
    esp_err_t err = esp_pm_configure(&cfg);
    if (err != ESP_OK && s_pm_ok) {
        ESP_LOGW(TAG, "esp_pm_configure: %s", esp_err_to_name(err));
    }
    s_pm_ok = err == ESP_OK;
#else
    (void)display_on;
#endif
}

static const char *i2c_chip_name(uint8_t addr)
{
    switch (addr) {
    case 0x18: return "ES8311 speaker codec";
    case 0x20: return "TCA9554 IO expander";
    case 0x34: return "AXP2101 power";
    case 0x40: return "ES7210 mic codec";
    case 0x51: return "PCF85063 RTC";
    case 0x5A: return "CST9217 touch";
    case 0x6B: return "QMI8658 IMU";
    default:   return "?";
    }
}

/* Every address that answers, logged, so a boot log says which board this is. */
static void i2c_scan(bool found[128])
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    int count = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        found[addr] = i2c_master_probe(bus, addr, 20) == ESP_OK;
        if (found[addr]) {
            ESP_LOGI(TAG, "I2C 0x%02X: %s", addr, i2c_chip_name(addr));
            count++;
        }
    }
    ESP_LOGI(TAG, "I2C scan: %d device(s)", count);
}

/* What bsp_audio_init(NULL) would do, with the 1.75C's MCLK pin. */
static void audio_init_c(void)
{
    const i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(22050),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = C_I2S_MCLK_GPIO,
            .bclk = BSP_I2S_SCLK,
            .ws = BSP_I2S_LCLK,
            .dout = BSP_I2S_DOUT,
            .din = BSP_I2S_DSIN,
        },
    };
    esp_err_t err = bsp_audio_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "I2S init failed: %s", esp_err_to_name(err));
    }
}

/*
 * The 1.75C's LCD and touch resets are plain GPIOs the BSP does not know about:
 * its panel driver pulses GPIO39 (the 1.75's LCD reset), which goes nowhere here.
 * At boot both are pulsed; on wake only the LCD's, to bring the panel out of
 * deep standby (nothing but a hardware reset does that).
 */
static void reset_pulse_c(bool touch_too)
{
    uint64_t pins = 1ULL << C_LCD_RST_GPIO;
    if (touch_too) {
        pins |= 1ULL << C_TP_RST_GPIO;
    }
    const gpio_config_t rst = {
        .pin_bit_mask = pins,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&rst);
    gpio_set_level(C_LCD_RST_GPIO, 0);
    if (touch_too) {
        gpio_set_level(C_TP_RST_GPIO, 0);
    }
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(C_LCD_RST_GPIO, 1);
    if (touch_too) {
        gpio_set_level(C_TP_RST_GPIO, 1);
    }
    vTaskDelay(pdMS_TO_TICKS(120));
}

esp_err_t board_init(void)
{
    esp_err_t err = bsp_i2c_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C init failed: %s", esp_err_to_name(err));
        return err;
    }

    static bool found[128];
    i2c_scan(found);

    if (found[TCA9554_ADDR]) {
        s_expander = bsp_io_expander_init();
    }
    if (s_expander && esp_io_expander_set_dir(s_expander, PWR_EXIO_PIN, IO_EXPANDER_INPUT) == ESP_OK) {
        ESP_LOGI(TAG, "variant: ESP32-S3-Touch-AMOLED-1.75, PWR on TCA9554 EXIO4");
    } else if (!found[TCA9554_ADDR] && !found[PCF85063_ADDR]) {
        /* Neither of the two chips only the 1.75 has: this is a 1.75C. */
        s_board_c = true;
        s_pwr_gpio = true;
        const gpio_config_t pwr = {
            .pin_bit_mask = 1ULL << C_PWR_GPIO,
            .mode = GPIO_MODE_INPUT,
        };
        gpio_config(&pwr);
        audio_init_c();
        ESP_LOGI(TAG, "variant: no TCA9554 (0x20) or RTC (0x51), so ESP32-S3-Touch-AMOLED-1.75C wiring: PWR on GPIO3");
    } else {
        s_expander = NULL;
        ESP_LOGW(TAG, "variant: 1.75 without a working TCA9554 at 0x20: PWR button unavailable");
    }

    const gpio_config_t boot = {
        .pin_bit_mask = 1ULL << BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&boot);

    axp_setup();
    pm_set(true);
    return ESP_OK;
}

bool board_pwr_pressed(void)
{
    if (s_pwr_gpio) {
        return gpio_get_level(C_PWR_GPIO) == 1;
    }
    if (!s_expander) {
        return false;
    }
    uint32_t levels = 0;
    if (esp_io_expander_get_level(s_expander, PWR_EXIO_PIN, &levels) != ESP_OK) {
        return false;
    }
    return (levels & PWR_EXIO_PIN) != 0;
}

bool board_boot_pressed(void)
{
    return gpio_get_level(BOOT_GPIO) == 0;
}

/* Only while LVGL is paused: then nothing else reads the chip. */
static bool touch_pressed(void)
{
    if (!s_touch || esp_lcd_touch_read_data(s_touch) != ESP_OK) {
        return false;
    }
    esp_lcd_touch_point_data_t point;
    uint8_t count = 0;
    return esp_lcd_touch_get_data(s_touch, &point, &count, 1) == ESP_OK && count > 0;
}

/*
 * The CST9217 sleeps on command D1 05 (the CST92xx deep sleep) and only a
 * hardware reset wakes it, so it is put to sleep only where its reset pin is
 * known: GPIO2 on the 1.75C, the BSP's (GPIO40) on the 1.75.
 */
static gpio_num_t touch_reset_gpio(void)
{
    if (!s_touch) {
        return GPIO_NUM_NC;
    }
    return s_board_c ? C_TP_RST_GPIO : s_touch->config.rst_gpio_num;
}

static bool touch_sleep(void)
{
    if (touch_reset_gpio() == GPIO_NUM_NC) {
        return false;
    }
    const uint8_t deep_sleep = 0x05;
    esp_err_t err = esp_lcd_panel_io_tx_param(s_touch->io, 0xD1, &deep_sleep, 1);
    if (err != ESP_OK) {
        /* Awake then, and LVGL is paused: a touch still does nothing. */
        ESP_LOGW(TAG, "touch sleep: %s", esp_err_to_name(err));
    }
    return true;
}

/* On the 1.75C the reset is pulsed with the panel's (reset_pulse_c). */
static void touch_reset(void)
{
    gpio_num_t rst = touch_reset_gpio();
    gpio_set_level(rst, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(rst, 1);
    vTaskDelay(pdMS_TO_TICKS(60));
}

/* The CO5300 takes whole pixel pairs: start on an even pixel, end on an odd one. */
static void rounder_cb(lv_event_t *e)
{
    lv_area_t *a = (lv_area_t *)lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

lv_display_t *board_display_start(void)
{
    /* What bsp_display_start() does, but keeping the panel handle for sleep. */
    esp_lv_adapter_config_t lv_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    if (esp_lv_adapter_init(&lv_cfg) != ESP_OK) {
        return NULL;
    }

    if (s_board_c) {
        reset_pulse_c(true);
    }
    const bsp_display_config_t disp_config = {
        .max_transfer_sz = BSP_LCD_H_RES * BSP_LCD_V_RES * BSP_LCD_BITS_PER_PIXEL / 8,
    };
    if (bsp_display_new(&disp_config, &s_panel, &s_panel_io) != ESP_OK) {
        return NULL;
    }

    esp_lv_adapter_display_config_t disp_cfg = {
        .panel = s_panel,
        .panel_io = s_panel_io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = BSP_LCD_H_RES,
            .ver_res = BSP_LCD_V_RES,
            .buffer_height = 50,
            .use_psram = true,
            .enable_ppa_accel = false,
            .require_double_buffer = true,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    s_disp = esp_lv_adapter_register_display(&disp_cfg);
    if (!s_disp) {
        return NULL;
    }
    lv_display_add_event_cb(s_disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);

    const bsp_display_cfg_t touch_cfg = {
        .touch_flags = { .swap_xy = 0, .mirror_x = 1, .mirror_y = 1 },
    };
    if (bsp_touch_new(&touch_cfg, &s_touch) == ESP_OK && s_touch) {
        const esp_lv_adapter_touch_config_t tcfg = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(s_disp, s_touch);
        if (!esp_lv_adapter_register_touch(&tcfg)) {
            ESP_LOGW(TAG, "touch not registered with LVGL");
        }
    } else {
        ESP_LOGW(TAG, "CST9217 touch not found");
    }

    bsp_display_brightness_set(CONFIG_TIMER_BRIGHTNESS);
    if (esp_lv_adapter_start() != ESP_OK) {
        return NULL;
    }
    s_display_on = true;
    return s_disp;
}

static void log_if_failed(const char *what, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: %s", what, esp_err_to_name(err));
    }
}

void board_display_set(bool on, const char *why)
{
    if (on == s_display_on || !s_panel) {
        return;
    }
    if (!on) {
        esp_lv_adapter_pause(-1);
        bsp_display_brightness_set(0);
        log_if_failed("display off", esp_lcd_panel_disp_on_off(s_panel, false));
        log_if_failed("panel sleep", esp_lcd_panel_disp_sleep(s_panel, true));   /* SLPIN + deep standby */
        s_touch_asleep = touch_sleep();
        s_display_on = false;
        pm_set(false);
        ESP_LOGI(TAG, "display off: %s", why);
    } else {
        ESP_LOGI(TAG, "display on: %s", why);
        pm_set(true);
        if (s_board_c) {
            reset_pulse_c(s_touch_asleep);
            ESP_LOGI(TAG, "%s", s_touch_asleep ? "panel and touch reset on GPIO1, GPIO2 (1.75C)"
                                               : "panel reset on GPIO1 (1.75C)");
        } else if (s_touch_asleep) {
            touch_reset();
        }
        if (s_touch_asleep) {
            s_touch_asleep = false;
            if (esp_lcd_touch_read_data(s_touch) == ESP_OK) {
                ESP_LOGI(TAG, "touch awake");
            } else {
                ESP_LOGW(TAG, "touch did not answer after its reset");
            }
        }
        /* Out of deep standby the panel is reset and initialised again: its RAM is gone. */
        log_if_failed("panel wake", esp_lcd_panel_disp_sleep(s_panel, false));
        bsp_display_brightness_set(0);   /* its init sequence may light it with stale RAM */
        log_if_failed("display on", esp_lcd_panel_disp_on_off(s_panel, true));
        /*
         * A finger resting on the screen as a button wakes it must not press
         * what is under it: LVGL resumes once it is lifted (or after a second).
         */
        for (int i = 0; i < 50 && touch_pressed(); i++) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        esp_lv_adapter_resume();
        if (board_lock()) {
            lv_obj_invalidate(lv_screen_active());
            board_unlock();
        }
        /* Let the first full frame land before lighting the panel. */
        vTaskDelay(pdMS_TO_TICKS(60));
        log_if_failed("brightness", bsp_display_brightness_set(CONFIG_TIMER_BRIGHTNESS));
        s_display_on = true;
        ESP_LOGI(TAG, "display lit, brightness %d%%", CONFIG_TIMER_BRIGHTNESS);
    }
}

bool board_display_is_on(void)
{
    return s_display_on;
}

bool board_battery(int *percent, bool *charging)
{
    uint8_t st1, st2, pct;
    if (axp_read(AXP_STATUS1, &st1) != ESP_OK || !(st1 & 0x08)) {
        return false;
    }
    if (axp_read(AXP_STATUS2, &st2) != ESP_OK || axp_read(AXP_BAT_PERCENT, &pct) != ESP_OK) {
        return false;
    }
    *percent = pct > 100 ? 100 : pct;
    *charging = ((st2 >> 5) & 0x03) == 0x01;
    return true;
}

bool board_lock(void)
{
    return esp_lv_adapter_lock(-1) == ESP_OK;
}

void board_unlock(void)
{
    esp_lv_adapter_unlock();
}
