#include "bean_mode.h"

#include "bean.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mic.h"

static const char *TAG = "bean";

#define FRAME_US  33333         /* 30 fps */
#define STRIP     16
#define MAX_SPANS (((BEAN_SIZE + STRIP - 1) / STRIP) * 3)

typedef struct {
    int16_t x0, x1, y0, y1;
} span_t;

static lv_display_t *s_disp;
static uint16_t *s_buf[2];
static TaskHandle_t s_task;
static SemaphoreHandle_t s_done;
static volatile bool s_want;
static bool s_on;
static span_t s_spans[MAX_SPANS];

static void *alloc_slow(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void bean_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        bool full = true;
        int64_t next = esp_timer_get_time();
        while (s_want) {
            bean_sound_t snd;
            mic_get(&snd);
            bean_frame((float)(esp_timer_get_time() % 3600000000LL) / 1e6f, &snd);

            int n = 0;
            for (int y = 0; y < BEAN_SIZE; y += STRIP) {
                int y1 = y + STRIP > BEAN_SIZE ? BEAN_SIZE : y + STRIP;
                int16_t xa[3], xb[3];
                int k = bean_spans(y, y1, full, xa, xb);
                for (int i = 0; i < k; i++) {
                    s_spans[n++] = (span_t){xa[i], xb[i], (int16_t)y, (int16_t)y1};
                }
            }
            /*
             * Ping-pong: one strip draws while the other goes out. Transfers run
             * in order, so waiting for the second buffer's means the first's is
             * done too; the last of a frame always waits.
             */
            for (int i = 0; i < n; i++) {
                const span_t *s = &s_spans[i];
                uint16_t *buf = s_buf[i & 1];
                bean_render(s->x0, s->y0, s->x1, s->y1, buf);
                bool wait = (i & 1) || i == n - 1;
                esp_lv_adapter_dummy_draw_blit(s_disp, s->x0, s->y0, s->x1, s->y1, buf, wait);
            }
            full = false;

            next += FRAME_US;
            int64_t now = esp_timer_get_time();
            if (next < now) {
                next = now; /* late: don't rush to catch up */
            } else {
                vTaskDelay(pdMS_TO_TICKS((next - now + 500) / 1000));
            }
        }
        xSemaphoreGive(s_done);
    }
}

void bean_mode_init(lv_display_t *disp)
{
    s_disp = disp;
    for (int i = 0; i < 2; i++) {
        s_buf[i] = heap_caps_malloc(BEAN_SIZE * STRIP * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    }
    s_done = xSemaphoreCreateBinary();
    if (!s_disp || !s_buf[0] || !s_buf[1] || !s_done || !bean_init(alloc_slow) ||
        xTaskCreatePinnedToCore(bean_task, "bean", 4096, NULL, 3, &s_task, 1) != pdPASS) {
        ESP_LOGE(TAG, "no memory for Bean: the mode stays dark");
        s_task = NULL;
    }
}

void bean_mode_set(bool on)
{
    if (on == s_on || !s_task) {
        return;
    }
    s_on = on;
    if (on) {
        esp_lv_adapter_set_dummy_draw(s_disp, true);
        mic_start();
        bean_init(alloc_slow); /* fresh springs, no jump from the last time */
        s_want = true;
        xTaskNotifyGive(s_task);
    } else {
        s_want = false;
        xSemaphoreTake(s_done, portMAX_DELAY);
        mic_stop();
        esp_lv_adapter_set_dummy_draw(s_disp, false);
    }
}
