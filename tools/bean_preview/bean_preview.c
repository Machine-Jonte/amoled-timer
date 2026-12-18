/*
 * Renders Bean mode on the Mac with the firmware's own main/bean.c, the way
 * the board does it (strips, only the spans that change, over the frame
 * before), to PPM frames that build.sh turns into an mp4 and a GIF.
 *
 *   bean_preview <out dir> [seconds]
 *
 * The sound is made up: quiet, someone talking, a laugh, quiet again.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bean.h"

#define FPS   30
#define STRIP 16

static uint16_t fb[BEAN_SIZE * BEAN_SIZE];
static uint16_t strip[BEAN_SIZE * STRIP];

static float hash(int i)
{
    unsigned x = (unsigned)i * 2654435761u;
    x ^= x >> 13;
    x *= 0x5bd1e995u;
    x ^= x >> 15;
    return (float)(x & 0xFFFF) / 65535.0f;
}

/* What the mic would hand over at time t: a talking voice in syllables. */
static void sound_at(float t, float *lo, float *hi)
{
    *lo = 0.02f * hash((int)(t * 50));
    *hi = 0.02f * hash((int)(t * 50) + 7);
    float talk = 0.0f;
    if (t > 3.0f && t < 9.5f) {
        talk = 1.0f;
    }
    if (t > 11.0f && t < 12.6f) {
        talk = 1.3f; /* a laugh: brighter, quicker */
    }
    if (talk <= 0) {
        return;
    }
    float rate = talk > 1.1f ? 7.0f : 4.3f;
    int syl = (int)(t * rate);
    float ph = t * rate - syl;
    float gap = hash(syl * 3) < 0.18f ? 0.0f : 1.0f;   /* a pause between words */
    float amp = (0.65f + 0.35f * hash(syl * 5 + 1)) * gap;
    float env = sinf(3.14159f * fminf(ph / 0.8f, 1.0f));
    env = env < 0 ? 0 : env;
    float bright = talk > 1.1f ? 0.8f : 0.25f + 0.5f * hash(syl * 7 + 2);
    *lo += amp * env * (1.0f - 0.4f * bright);
    *hi += amp * env * bright;
}

static float follow(float env, float v)
{
    return env + (v - env) * (v > env ? 0.49f : 0.064f);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <out dir> [seconds]\n", argv[0]);
        return 2;
    }
    float seconds = argc > 2 ? (float)atof(argv[2]) : 15.0f;
    if (!bean_init(malloc)) {
        fprintf(stderr, "bean_init failed\n");
        return 1;
    }
    bean_sound_t snd = {0};
    long px_total = 0;
    int px_max = 0;
    int frames = (int)(seconds * FPS);
    for (int f = 0; f < frames; f++) {
        float t = (float)f / FPS;
        /* The mic task runs at 50 Hz: step its envelope that often. */
        for (int k = 0; k < 5; k++) {
            float lo, hi;
            sound_at(t + k * 0.0067f, &lo, &hi);
            float lvl = fminf(1.0f, sqrtf(lo * lo + hi * hi));
            snd.level = follow(snd.level, lvl);
            snd.low = follow(snd.low, lo);
            snd.high = follow(snd.high, hi);
        }
        bean_frame(t, &snd);
        int px = 0;
        for (int y = 0; y < BEAN_SIZE; y += STRIP) {
            int y1 = y + STRIP > BEAN_SIZE ? BEAN_SIZE : y + STRIP;
            int16_t xa[3], xb[3];
            int n = bean_spans(y, y1, f == 0, xa, xb);
            for (int i = 0; i < n; i++) {
                int w = xb[i] - xa[i];
                bean_render(xa[i], y, xb[i], y1, strip);
                for (int r = 0; r < y1 - y; r++) {
                    memcpy(&fb[(y + r) * BEAN_SIZE + xa[i]], &strip[r * w], (size_t)w * 2);
                }
                px += w * (y1 - y);
            }
        }
        if (f > 0) {
            px_total += px;
            px_max = px > px_max ? px : px_max;
        }

        char path[512];
        snprintf(path, sizeof path, "%s/f%04d.ppm", argv[1], f);
        FILE *out = fopen(path, "wb");
        if (!out) {
            perror(path);
            return 1;
        }
        fprintf(out, "P6\n%d %d\n255\n", BEAN_SIZE, BEAN_SIZE);
        static uint8_t row[BEAN_SIZE * 3];
        for (int y = 0; y < BEAN_SIZE; y++) {
            for (int x = 0; x < BEAN_SIZE; x++) {
                uint16_t v = fb[y * BEAN_SIZE + x];
                v = (uint16_t)(v >> 8 | v << 8);
                row[x * 3] = (uint8_t)((v >> 11) * 255 / 31);
                row[x * 3 + 1] = (uint8_t)((v >> 5 & 63) * 255 / 63);
                row[x * 3 + 2] = (uint8_t)((v & 31) * 255 / 31);
            }
            fwrite(row, 1, sizeof row, out);
        }
        fclose(out);
    }
    printf("%d frames; pixels sent per frame: mean %ld, max %d (of %d)\n", frames,
           frames > 1 ? px_total / (frames - 1) : 0, px_max, BEAN_SIZE * BEAN_SIZE);
    return 0;
}
