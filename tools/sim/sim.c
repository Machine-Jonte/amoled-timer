/*
 * Renders main/ui.c with LVGL on the host, for screenshots: no board, a fake
 * clock, a few states of the timekeeper side by side in one picture (PPM).
 *   tools/sim/build.sh   ->  tools/sim/build/screens.ppm (and .png on macOS)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"
#include "timekeeper.h"
#include "ui.h"

#define W 466
#define H 466
#define GAP 24
#define COLS 3
#define ROWS 2

static uint32_t s_fb[W * H];
static uint32_t s_tick_ms;
static int64_t s_now_us;
static timekeeper_t s_tk;

static uint32_t tick_cb(void) { return s_tick_ms; }
static int64_t now_us(void) { return s_now_us; }
static void nop(void) {}
static void nop_preset(int32_t s) { (void)s; }

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    for (int y = area->y1; y <= area->y2; y++) {
        memcpy(&s_fb[y * W + area->x1], px, (size_t)(area->x2 - area->x1 + 1) * 4);
        px += (area->x2 - area->x1 + 1) * 4;
    }
    lv_display_flush_ready(disp);
}

static void settle(lv_display_t *disp)
{
    for (int i = 0; i < 40; i++) {
        s_tick_ms += 10;
        lv_timer_handler();
    }
    ui_refresh();
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp);
}

static void blit(uint8_t *out, int out_w, int tile)
{
    int ox = GAP + (tile % COLS) * (W + GAP);
    int oy = GAP + (tile / COLS) * (H + GAP);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int dx = 2 * x - (W - 1), dy = 2 * y - (H - 1);
            if (dx * dx + dy * dy > W * W) {
                continue;   /* the panel is round */
            }
            uint32_t c = s_fb[y * W + x];
            uint8_t *p = &out[((oy + y) * out_w + ox + x) * 3];
            p[0] = (c >> 16) & 0xFF;
            p[1] = (c >> 8) & 0xFF;
            p[2] = c & 0xFF;
        }
    }
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "screens.ppm";
    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t *disp = lv_display_create(W, H);
    static uint32_t buf[W * H];
    lv_display_set_buffers(disp, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(disp, flush_cb);

    s_now_us = 1000000;
    tk_init(&s_tk, 5 * 60);
    const ui_callbacks_t cb = { .now_us = now_us, .reset = nop, .dismiss = nop, .preset_changed = nop_preset };
    ui_init(&s_tk, &cb);
    ui_set_battery(true, 84, false);

    int out_w = GAP + COLS * (W + GAP), out_h = GAP + ROWS * (H + GAP);
    uint8_t *out = malloc((size_t)out_w * out_h * 3);
    memset(out, 0x26, (size_t)out_w * out_h * 3);
    int tile = 0;

    /* 1. Stopwatch running, 12:34.5 */
    tk_press(&s_tk, s_now_us);
    s_now_us += 754500000;
    settle(disp); blit(out, out_w, tile++);

    /* 2. Stopwatch paused past an hour: smaller digits, Reset */
    s_now_us += 3600000000LL;
    tk_press(&s_tk, s_now_us);
    settle(disp); blit(out, out_w, tile++);

    /* 3. Timer, setting the time with the wheels */
    tk_switch_mode(&s_tk);
    tk_set_preset(&s_tk, 25 * 60);
    ui_sync_preset();
    settle(disp); blit(out, out_w, tile++);

    /* 4. Timer running, 17:42 left of 25:00 */
    tk_press(&s_tk, s_now_us);
    s_now_us += (int64_t)(25 * 60 - 17 * 60 - 42) * 1000000 - 300000;
    settle(disp); blit(out, out_w, tile++);

    /* 5. Timer paused */
    tk_press(&s_tk, s_now_us);
    ui_set_battery(true, 62, true);
    settle(disp); blit(out, out_w, tile++);

    /* 6. Time is up (the red half of the flash) */
    tk_press(&s_tk, s_now_us);
    s_now_us = s_tk.tm_deadline_us;
    tk_tick(&s_tk, s_now_us);
    s_now_us += 100000;
    if ((s_now_us / 500000) % 2) {
        s_now_us += 500000;   /* show the red half of the flash */
    }
    settle(disp); blit(out, out_w, tile++);

    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return 1;
    }
    fprintf(f, "P6\n%d %d\n255\n", out_w, out_h);
    fwrite(out, 3, (size_t)out_w * out_h, f);
    fclose(f);
    printf("wrote %s (%dx%d)\n", path, out_w, out_h);
    return 0;
}
