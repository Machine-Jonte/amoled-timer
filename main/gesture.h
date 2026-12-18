/*
 * Single, double and long presses from a polled button level. Pure logic, so
 * test/test_logic.c can run it on a computer.
 *
 * A press reports GS_SINGLE at once, when the button goes down, so start and
 * pause feel instant. If a second press follows within GS_DOUBLE_GAP_US of
 * the release, GS_DOUBLE is reported: the caller undoes what the first press
 * did and acts on the double press instead. Holding the first press for
 * GS_LONG_US reports GS_LONG (while still held).
 *
 * A caller that must not act until it knows the press stays single (BOOT turns
 * the screen off) waits for GS_SINGLE_DONE: reported once the gap after a short
 * single press closes with no second press.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define GS_DOUBLE_GAP_US   (350 * 1000)  /* release -> second press */
#define GS_LONG_US         (1200 * 1000) /* hold for a long press */
#define GS_RELEASE_MIN_US  (30 * 1000)   /* a release shorter than this is contact bounce */

typedef enum {
    GS_NONE = 0,
    GS_SINGLE,
    GS_DOUBLE,
    GS_LONG,
    GS_SINGLE_DONE, /* the single press stayed single (no double, no long) */
} gs_event_t;

typedef enum {
    GS_PHASE_IDLE = 0,
    GS_PHASE_FIRST_DOWN,
    GS_PHASE_WAIT_SECOND,
    GS_PHASE_SECOND_DOWN,
} gs_phase_t;

typedef struct {
    gs_phase_t phase;
    int64_t pressed_at;
    int64_t released_at;    /* when the debounced release happened */
    int64_t raw_up_since;   /* when the raw level last went up; 0 while down */
    bool long_sent;
} gesture_t;

void gesture_init(gesture_t *g);
/* Feed the raw level (true = pressed) every poll; returns what happened. */
gs_event_t gesture_update(gesture_t *g, bool pressed, int64_t now_us);
/* Is a gesture still open (a double press could still come)? */
bool gesture_busy(const gesture_t *g);
