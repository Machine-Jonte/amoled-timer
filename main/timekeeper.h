/*
 * The stopwatch and the countdown, as plain state: no hardware, no LVGL, so
 * test/test_logic.c runs it on a computer. Every call takes the current time
 * in microseconds (esp_timer_get_time() on the board).
 *
 * The two clocks are independent: a running stopwatch keeps running while you
 * set a timer, and a running timer still rings while the stopwatch is shown.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    TK_MODE_STOPWATCH = 0,
    TK_MODE_TIMER,
    TK_MODE_BEAN,      /* no clock: Bean listens (both clocks keep counting) */
    TK_MODE_COUNT,
} tk_mode_t;

typedef enum {
    TK_IDLE = 0,   /* stopwatch at zero / timer being set */
    TK_RUNNING,
    TK_PAUSED,
    TK_RINGING,    /* timer only: reached zero, alarm on */
} tk_state_t;

/* An alarm nobody dismisses stops by itself after this long. */
#define TK_RING_TIMEOUT_US (60LL * 1000 * 1000)
/* Longest timer that can be set: 9:59:59. */
#define TK_TIMER_MAX_S (9 * 3600 + 59 * 60 + 59)

typedef struct {
    tk_mode_t mode;            /* the clock on screen, and the one PWR controls */

    tk_state_t sw_state;       /* TK_IDLE, TK_RUNNING or TK_PAUSED */
    int64_t sw_accum_us;       /* time counted before the current run */
    int64_t sw_started_us;     /* when the current run began */

    tk_state_t tm_state;
    int32_t tm_preset_s;       /* what the timer is set to */
    int64_t tm_left_us;        /* time left while paused / idle */
    int64_t tm_deadline_us;    /* when a running timer reaches zero */
    int64_t tm_ring_since_us;  /* when the alarm started */
} timekeeper_t;

typedef enum {
    TK_EVT_NONE = 0,
    TK_EVT_EXPIRED,       /* the timer just reached zero: alarm on */
    TK_EVT_RING_TIMEOUT,  /* the alarm ran for TK_RING_TIMEOUT_US: alarm off */
} tk_event_t;

void tk_init(timekeeper_t *tk, int32_t preset_s);

/* PWR single press: start / pause the clock on screen; dismisses an alarm.
 * With Bean on screen it only dismisses. */
void tk_press(timekeeper_t *tk, int64_t now_us);
/* BOOT double press: the next screen, stopwatch -> timer -> Bean -> stopwatch. */
void tk_switch_mode(timekeeper_t *tk);
/* Back to zero (stopwatch) or back to the set time (timer); nothing for Bean. */
void tk_reset(timekeeper_t *tk, int64_t now_us);
/* Silence a ringing timer; it goes back to its set time. */
bool tk_dismiss(timekeeper_t *tk);
/* Change the timer's set time; only while it is being set (TK_IDLE). */
bool tk_set_preset(timekeeper_t *tk, int32_t seconds);

/* Call often: reports the moment the timer reaches zero, and the alarm timeout. */
tk_event_t tk_tick(timekeeper_t *tk, int64_t now_us);

int64_t tk_stopwatch_us(const timekeeper_t *tk, int64_t now_us);
int64_t tk_timer_left_us(const timekeeper_t *tk, int64_t now_us);
bool tk_ringing(const timekeeper_t *tk);
/* Is anything counting (so the device should not idle)? */
bool tk_any_running(const timekeeper_t *tk);

/*
 * Text for the big digits. Stopwatch: "MM:SS" with tenths in *tenths ("7"),
 * or "H:MM:SS" / "HH:MM:SS" from an hour on (tenths ""). Timer: whole seconds
 * rounded up, "MM:SS" or "H:MM:SS"; tenths always "".
 */
void tk_format(int64_t us, bool countdown, bool force_hours, char *digits, int digits_len,
               char *tenths, int tenths_len);
