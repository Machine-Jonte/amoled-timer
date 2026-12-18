/*
 * Bean mode on the panel: while on, LVGL is set aside (the adapter's dummy
 * draw) and a task of its own draws main/bean.c at a steady 30 fps straight
 * to the screen, listening through the mic.
 */
#pragma once

#include <stdbool.h>

#include "lvgl.h"

/* Builds the tables (PSRAM) and the strip buffers; once, at start. */
void bean_mode_init(lv_display_t *disp);

/* Starts or stops Bean (no-op if already so). Stopping returns once the
 * panel and the mic are free again, and LVGL redraws the whole screen. */
void bean_mode_set(bool on);

/*
 * Bean answers now: the thinking beat, then its reply on the speaker. It also
 * does so by itself, once each time it comes on screen, when someone has
 * talked and the room has then been quiet for a second.
 */
void bean_mode_cue(void);
