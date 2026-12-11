#include "app.h"

#include "beeper.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gesture.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "timekeeper.h"
#include "ui.h"

static const char *TAG = "app";

#define POLL_ON_MS       20
#define POLL_OFF_MS      50
#define BATTERY_US       (30LL * 1000 * 1000)
#define NVS_NS           "timer"
#define NVS_KEY_PRESET   "preset"

/* Changed only with the LVGL lock held (board_lock), here or in a UI callback. */
static timekeeper_t s_tk;
static int32_t s_saved_preset;

static int64_t now_us(void)
{
    return esp_timer_get_time();
}

static int32_t preset_load(void)
{
    nvs_handle_t h;
    int32_t v = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_i32(h, NVS_KEY_PRESET, &v);
        nvs_close(h);
    }
    return v;
}

static void preset_save(int32_t v)
{
    if (v == s_saved_preset) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_i32(h, NVS_KEY_PRESET, v) == ESP_OK && nvs_commit(h) == ESP_OK) {
            s_saved_preset = v;
        }
        nvs_close(h);
    }
}

/* UI callbacks: they run in the LVGL task, which holds the lock. */
static void on_reset(void)
{
    tk_reset(&s_tk, now_us());
}

static void on_dismiss(void)
{
    tk_dismiss(&s_tk);
}

static void on_preset(int32_t seconds)
{
    tk_set_preset(&s_tk, seconds);
}

static void control_task(void *arg)
{
    gesture_t pwr;
    gesture_init(&pwr);
    timekeeper_t before_single = s_tk;   /* undone when the press turns out to be a double */
    bool have_before = false;
    bool pwr_woke = false;               /* the PWR gesture that woke the screen: ignored */
    bool boot_was_down = board_boot_pressed();
    bool was_ringing = false;
    bool was_running_timer = false;
    int64_t battery_at = 0;

    for (;;) {
        int64_t now = now_us();
        bool display_on = board_display_is_on();
        bool wake = false;
        const char *why = NULL;

        gs_event_t ev = gesture_update(&pwr, board_pwr_pressed(), now);
        bool boot_down = board_boot_pressed();
        bool boot_press = boot_down && !boot_was_down;
        boot_was_down = boot_down;

        /*
         * With the screen off, a PWR press only wakes it: starting or stopping
         * a clock you cannot see is a surprise. The rest of that gesture (a
         * second press, a hold) is ignored too.
         */
        if (pwr_woke && !gesture_busy(&pwr)) {
            pwr_woke = false;
        }
        if (ev == GS_SINGLE && !display_on) {
            pwr_woke = true;
            wake = true;
            why = "PWR";
        }
        if (pwr_woke) {
            ev = GS_NONE;
        }
        if (!display_on && !wake && board_touch_pressed()) {
            wake = true;
            why = "touch";
        }

        board_lock();
        switch (ev) {
        case GS_SINGLE:
            if (tk_ringing(&s_tk)) {
                tk_dismiss(&s_tk);
                have_before = false;
            } else {
                before_single = s_tk;
                have_before = true;
                tk_press(&s_tk, now);
            }
            break;
        case GS_DOUBLE:
            if (have_before) {
                s_tk = before_single;
            }
            have_before = false;
            tk_switch_mode(&s_tk);
            break;
        case GS_LONG:
            have_before = false;
            tk_reset(&s_tk, now);
            break;
        default:
            break;
        }
        if (boot_press) {
            if (tk_ringing(&s_tk)) {
                tk_dismiss(&s_tk);
            } else if (!display_on) {
                wake = true;
                why = "BOOT";
            }
        }

        if (tk_tick(&s_tk, now) == TK_EVT_EXPIRED) {
            ESP_LOGI(TAG, "timer expired");
            have_before = false;
            if (!display_on && !wake) {
                wake = true;
                why = "timer expired";
            }
        }

        bool ringing = tk_ringing(&s_tk);
        bool running_timer = s_tk.tm_state == TK_RUNNING;
        int32_t preset = s_tk.tm_preset_s;
        if (ringing != was_ringing && !ringing && display_on) {
            ui_sync_preset();
        }
        if (display_on && (ev != GS_NONE || boot_press)) {
            if (ev == GS_LONG || ev == GS_DOUBLE) {
                ui_sync_preset();
            }
            ui_refresh();
        }
        board_unlock();

        if (ringing != was_ringing) {
            beeper_alarm(ringing);
            was_ringing = ringing;
        }
        if (running_timer && !was_running_timer) {
            preset_save(preset);
        }
        was_running_timer = running_timer;

        if (wake) {
            board_display_set(true, why);
            if (board_lock()) {
                ui_sync_preset();
                ui_refresh();
                board_unlock();
            }
            battery_at = 0;
        } else if (boot_press && display_on && !ringing) {
            board_display_set(false, "BOOT");
        }

        if (board_display_is_on() && now - battery_at >= BATTERY_US) {
            int pct = 0;
            bool charging = false;
            bool present = board_battery(&pct, &charging);
            if (board_lock()) {
                ui_set_battery(present, pct, charging);
                board_unlock();
            }
            battery_at = now;
        }

        vTaskDelay(pdMS_TO_TICKS(board_display_is_on() || gesture_busy(&pwr) ? POLL_ON_MS : POLL_OFF_MS));
    }
}

void app_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    s_saved_preset = preset_load();
    tk_init(&s_tk, s_saved_preset);

    ESP_ERROR_CHECK(board_init());
    if (!board_display_start()) {
        ESP_LOGE(TAG, "display start failed");
    }
    const ui_callbacks_t cb = {
        .now_us = now_us,
        .reset = on_reset,
        .dismiss = on_dismiss,
        .preset_changed = on_preset,
    };
    if (board_lock()) {
        ui_init(&s_tk, &cb);
        board_unlock();
    }
    beeper_init();
    xTaskCreate(control_task, "control", 4096, NULL, 5, NULL);
}
