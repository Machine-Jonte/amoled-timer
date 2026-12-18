#include "beeper.h"

#include <math.h>
#include <string.h>

#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "beeper";

#define RATE        22050
#define TONE_HZ     2000.0f
#define CHUNK_MS    20
#define CHUNK       (RATE * CHUNK_MS / 1000)
#define FADE        (RATE * 4 / 1000)   /* 4 ms ramps, so the beeps do not click */

/* One cycle of the pattern, in 20 ms chunks: four short beeps, then a rest. */
static const uint8_t PATTERN[] = {
    1, 1, 1, 1, 1, 0, 0, 0, 0, 0,   /* 100 ms on, 100 ms off */
    1, 1, 1, 1, 1, 0, 0, 0, 0, 0,
    1, 1, 1, 1, 1, 0, 0, 0, 0, 0,
    1, 1, 1, 1, 1, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,   /* 400 ms rest */
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};

static esp_codec_dev_handle_t s_codec;
static TaskHandle_t s_task;
static volatile bool s_on;

static void fill(int16_t *buf, bool tone, bool fade_in, bool fade_out, float *phase)
{
    for (int i = 0; i < CHUNK; i++) {
        float s = 0;
        if (tone) {
            float env = 1.0f;
            if (fade_in && i < FADE) {
                env = (float)i / FADE;
            } else if (fade_out && i >= CHUNK - FADE) {
                env = (float)(CHUNK - 1 - i) / FADE;
            }
            s = sinf(*phase) * env * 0.9f;
            *phase += 2.0f * (float)M_PI * TONE_HZ / RATE;
            if (*phase > 2.0f * (float)M_PI) {
                *phase -= 2.0f * (float)M_PI;
            }
        }
        buf[i] = (int16_t)(s * 32767);
    }
}

static void beeper_task(void *arg)
{
    static int16_t buf[CHUNK];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!s_on) {
            continue;
        }
        esp_codec_dev_sample_info_t fs = {
            .bits_per_sample = 16,
            .channel = 1,
            .sample_rate = RATE,
        };
        if (esp_codec_dev_open(s_codec, &fs) != ESP_CODEC_DEV_OK) {
            ESP_LOGW(TAG, "codec open failed");
            continue;
        }
        esp_codec_dev_set_out_vol(s_codec, CONFIG_TIMER_ALARM_VOLUME);
        float phase = 0;
        const int n = sizeof(PATTERN);
        while (s_on) {
            for (int i = 0; i < n && s_on; i++) {
                bool tone = PATTERN[i];
                bool fade_in = tone && !PATTERN[(i + n - 1) % n];
                bool fade_out = tone && !PATTERN[(i + 1) % n];
                fill(buf, tone, fade_in, fade_out, &phase);
                esp_codec_dev_write(s_codec, buf, sizeof(buf));
            }
        }
        memset(buf, 0, sizeof(buf));
        esp_codec_dev_write(s_codec, buf, sizeof(buf));
        esp_codec_dev_close(s_codec);
    }
}

bool beeper_init(void)
{
    s_codec = bsp_audio_codec_speaker_init();
    if (!s_codec) {
        ESP_LOGW(TAG, "no speaker codec: the alarm will be silent");
        return false;
    }
    return xTaskCreate(beeper_task, "beeper", 4096, NULL, 4, &s_task) == pdPASS;
}

void beeper_alarm(bool on)
{
    if (!s_task || s_on == on) {
        return;
    }
    s_on = on;
    if (on) {
        xTaskNotifyGive(s_task);
    }
}

bool beeper_say(const int16_t *pcm, int n, int rate, volatile int *played, const volatile bool *go)
{
    if (!s_codec || s_on) {
        return false;
    }
    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = 16,
        .channel = 1,
        .sample_rate = rate,
    };
    if (esp_codec_dev_open(s_codec, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "codec open failed");
        return false;
    }
    esp_codec_dev_set_out_vol(s_codec, CONFIG_TIMER_ALARM_VOLUME);
    const int chunk = rate / 50;
    int i = 0;
    while (i < n && *go) {
        int k = n - i < chunk ? n - i : chunk;
        esp_codec_dev_write(s_codec, (void *)(pcm + i), k * sizeof(int16_t));
        i += k;
        *played = i;
    }
    /* Silence behind it (more than the DMA ring holds), so no words repeat. */
    static int16_t zero[CHUNK];
    for (int z = 0; z < 5; z++) {
        esp_codec_dev_write(s_codec, zero, sizeof(zero));
    }
    esp_codec_dev_close(s_codec);
    return i == n;
}
