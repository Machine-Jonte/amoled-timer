#include "bean_mode.h"

#include "bean.h"
#include "bean_voice.h"
#include "beeper.h"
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

/* The demo's turn-taking: talk for a while, then a quiet second, then Bean thinks. */
#define TALK_LEVEL   0.25f      /* above this, someone is talking */
#define QUIET_LEVEL  0.10f      /* below this, the room is quiet */
#define TALK_S       0.8f       /* enough talk to answer */
#define QUIET_S      1.0f       /* quiet that long ends the turn */
#define THINK_US     1300000    /* the pretend thinking */
#define LAG_SAMPLES  1200       /* the I2S DMA's queue: what plays lags what was written */

typedef struct {
    int16_t x0, x1, y0, y1;
} span_t;

typedef enum { ST_LISTEN, ST_THINK, ST_SPEAK, ST_DONE } state_t;

static lv_display_t *s_disp;
static uint16_t *s_buf[2];
static TaskHandle_t s_task, s_voice_task;
static SemaphoreHandle_t s_done;
static volatile bool s_want;
static bool s_on;
static span_t s_spans[MAX_SPANS];

/* Shared between the draw task, the voice task and bean_mode_cue. */
static volatile state_t s_state;
static volatile int64_t s_think_until;
static volatile bool s_voice_busy, s_speaking;
static volatile int s_played;

static void *alloc_slow(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

/*
 * The reply: the mic hands the bus to the speaker, the thinking beat runs
 * out, the clip plays, and the mic listens again.
 */
static void voice_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        mic_stop();
        while (s_want && esp_timer_get_time() < s_think_until) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if (s_want) {
            s_played = 0;
            s_speaking = true;
            s_state = ST_SPEAK;
            if (!beeper_say(bean_voice_pcm, bean_voice_len, BEAN_VOICE_RATE, &s_played, &s_want)) {
                ESP_LOGW(TAG, "the speaker is busy: no reply");
            }
            s_speaking = false;
        }
        s_state = ST_DONE;
        if (s_want) {
            mic_start();
        }
        s_voice_busy = false;
    }
}

static portMUX_TYPE s_cue_lock = portMUX_INITIALIZER_UNLOCKED;

/* Starts the reply, from the draw task (end of a turn) or PWR; once at a time. */
static void cue(void)
{
    if (!s_voice_task) {
        return;
    }
    taskENTER_CRITICAL(&s_cue_lock);
    bool busy = s_voice_busy;
    s_voice_busy = true;
    taskEXIT_CRITICAL(&s_cue_lock);
    if (busy) {
        return;
    }
    s_think_until = esp_timer_get_time() + THINK_US;
    s_state = ST_THINK;
    xTaskNotifyGive(s_voice_task);
}

/* What Bean hears and how it stands this frame; listens for the end of a turn. */
static bean_pose_t sense(bean_sound_t *snd, float dt, float *talk_s, float *quiet_s)
{
    state_t st = s_state;
    if (st == ST_SPEAK || st == ST_THINK) {
        snd->level = snd->low = snd->high = 0;
        if (st == ST_SPEAK) {
            /* Its own voice moves the membrane, in step with what is heard now. */
            int f = (s_played - LAG_SAMPLES) / BEAN_VOICE_FRAME;
            if (f >= 0 && f < bean_voice_frames && s_speaking) {
                snd->level = bean_voice_env[f][0] / 255.0f;
                snd->low = bean_voice_env[f][1] / 255.0f;
                snd->high = bean_voice_env[f][2] / 255.0f;
            }
            return BEAN_SPEAK;
        }
        return BEAN_THINK;
    }
    mic_get(snd);
    if (st == ST_LISTEN) {
        if (snd->level > TALK_LEVEL) {
            *talk_s += dt;
            *quiet_s = 0;
        } else if (snd->level < QUIET_LEVEL && *talk_s >= TALK_S) {
            *quiet_s += dt;
            if (*quiet_s >= QUIET_S) {
                ESP_LOGI(TAG, "%.1f s of talk, then quiet: thinking", *talk_s);
                cue();
            }
        }
    }
    return BEAN_LISTEN;
}

static void bean_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        bool full = true;
        int64_t next = esp_timer_get_time();
        float talk_s = 0, quiet_s = 0;
        while (s_want) {
            bean_sound_t snd;
            bean_pose_t pose = sense(&snd, FRAME_US / 1e6f, &talk_s, &quiet_s);
            bean_frame((float)(esp_timer_get_time() % 3600000000LL) / 1e6f, &snd, pose);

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
        return;
    }
    /* Above the draw task, so the speaker is never starved. */
    if (xTaskCreatePinnedToCore(voice_task, "bean_voice", 4096, NULL, 5, &s_voice_task, 0) != pdPASS) {
        ESP_LOGW(TAG, "no voice task: Bean only listens");
        s_voice_task = NULL;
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
        s_state = ST_LISTEN; /* each time Bean comes on screen, it answers once */
        mic_start();
        bean_init(alloc_slow); /* fresh springs, no jump from the last time */
        s_want = true;
        xTaskNotifyGive(s_task);
    } else {
        s_want = false;
        xSemaphoreTake(s_done, portMAX_DELAY);
        /* The voice stops within a chunk; let it close the speaker first. */
        for (int i = 0; i < 300 && s_voice_busy; i++) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        mic_stop();
        esp_lv_adapter_set_dummy_draw(s_disp, false);
    }
}

void bean_mode_cue(void)
{
    if (s_on && s_want) {
        cue();
    }
}
