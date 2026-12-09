/*
 * The screen, LVGL only: it draws what the timekeeper holds and calls back
 * when it is touched. All functions run under the LVGL lock.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "timekeeper.h"

typedef struct {
    int64_t (*now_us)(void);
    void (*reset)(void);                    /* the Reset button */
    void (*dismiss)(void);                  /* a touch while the alarm rings */
    void (*preset_changed)(int32_t seconds); /* the timer's wheels moved */
} ui_callbacks_t;

/* Build the screen; tk is read on every refresh (20 times a second). */
void ui_init(const timekeeper_t *tk, const ui_callbacks_t *cb);
/* Redraw from the timekeeper now, rather than at the next refresh. */
void ui_refresh(void);
/* Put the timer's wheels on its set time (after boot, after a reset). */
void ui_sync_preset(void);
/* present = false hides the battery reading. */
void ui_set_battery(bool present, int percent, bool charging);
