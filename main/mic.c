#include "mic.h"

#include <math.h>

#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "mic";

#define RATE   22050
#define CHUNK  441              /* 20 ms */
#define GAIN   30.0f            /* dB at the ES7210 */

typedef struct {
    float floor_db;             /* the room's noise, followed slowly upward */
    float env;                  /* the level, fast up, slow down */
} band_t;

static esp_codec_dev_handle_t s_codec;
static TaskHandle_t s_task;
static volatile bool s_on, s_open;
static volatile float s_level, s_low, s_high;

/* A band's RMS as 0..1 above its noise floor. */
static float band_level(band_t *b, float sum_sq)
{
    float rms = sqrtf(sum_sq / CHUNK) + 1.0f;
    float db = 20.0f * log10f(rms / 32768.0f);
    if (db < b->floor_db) {
        b->floor_db += (db - b->floor_db) * 0.3f;
    } else {
        b->floor_db += 0.02f;
    }
    b->floor_db = fminf(fmaxf(b->floor_db, -75.0f), -35.0f);
    float v = fminf(fmaxf((db - b->floor_db - 6.0f) / 30.0f, 0.0f), 1.0f);
    b->env += (v - b->env) * (v > b->env ? 0.49f : 0.064f);
    return b->env;
}

static void mic_task(void *arg)
{
    static int16_t buf[CHUNK];
    /* One-pole filters: DC out at about 80 Hz, the low band below about 500 Hz. */
    const float a_hp = expf(-2.0f * 3.14159265f * 80.0f / RATE);
    const float a_lp = 1.0f - expf(-2.0f * 3.14159265f * 500.0f / RATE);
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
            ESP_LOGW(TAG, "mic open failed");
            s_on = false;
            continue;
        }
        s_open = true;
        esp_codec_dev_set_in_gain(s_codec, GAIN);
        band_t all = {-55.0f, 0}, low = {-55.0f, 0}, high = {-55.0f, 0};
        float x_prev = 0, hp = 0, lp = 0;
        int warm = 10; /* the first chunks after opening carry a click */
        while (s_on) {
            if (esp_codec_dev_read(s_codec, buf, sizeof(buf)) != ESP_CODEC_DEV_OK) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            float e_all = 0, e_low = 0, e_high = 0;
            for (int i = 0; i < CHUNK; i++) {
                float x = buf[i];
                hp = a_hp * (hp + x - x_prev);
                x_prev = x;
                lp += (hp - lp) * a_lp;
                float h = hp - lp;
                e_all += hp * hp;
                e_low += lp * lp;
                e_high += h * h;
            }
            if (warm > 0) {
                warm--;
                continue;
            }
            s_level = band_level(&all, e_all);
            s_low = band_level(&low, e_low);
            s_high = band_level(&high, e_high);
        }
        esp_codec_dev_close(s_codec);
        s_level = s_low = s_high = 0;
        s_open = false;
    }
}

bool mic_start(void)
{
    if (!s_codec) {
        s_codec = bsp_audio_codec_microphone_init();
        if (!s_codec) {
            ESP_LOGW(TAG, "no microphone: Bean will only breathe");
            return false;
        }
        if (xTaskCreate(mic_task, "mic", 4096, NULL, 4, &s_task) != pdPASS) {
            s_codec = NULL;
            return false;
        }
    }
    s_on = true;
    xTaskNotifyGive(s_task);
    return true;
}

void mic_stop(void)
{
    s_on = false;
    /* A read takes 20 ms; wait for the close so the speaker can have the bus. */
    for (int i = 0; i < 20 && s_open; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void mic_get(bean_sound_t *out)
{
    out->level = s_level;
    out->low = s_low;
    out->high = s_high;
}
