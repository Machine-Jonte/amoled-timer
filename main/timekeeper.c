#include "timekeeper.h"

#include <stdio.h>

void tk_init(timekeeper_t *tk, int32_t preset_s)
{
    *tk = (timekeeper_t) {
        .mode = TK_MODE_STOPWATCH,
        .sw_state = TK_IDLE,
        .tm_state = TK_IDLE,
    };
    if (preset_s <= 0 || preset_s > TK_TIMER_MAX_S) {
        preset_s = 5 * 60;
    }
    tk->tm_preset_s = preset_s;
    tk->tm_left_us = (int64_t)preset_s * 1000000;
}

static void timer_to_idle(timekeeper_t *tk)
{
    tk->tm_state = TK_IDLE;
    tk->tm_left_us = (int64_t)tk->tm_preset_s * 1000000;
}

void tk_press(timekeeper_t *tk, int64_t now_us)
{
    if (tk_dismiss(tk) || tk->mode == TK_MODE_BEAN) {
        return;
    }
    if (tk->mode == TK_MODE_STOPWATCH) {
        if (tk->sw_state == TK_RUNNING) {
            tk->sw_accum_us += now_us - tk->sw_started_us;
            tk->sw_state = TK_PAUSED;
        } else {
            tk->sw_started_us = now_us;
            tk->sw_state = TK_RUNNING;
        }
        return;
    }
    switch (tk->tm_state) {
    case TK_IDLE:
    case TK_PAUSED:
        if (tk->tm_left_us <= 0) {
            break; /* nothing set */
        }
        tk->tm_deadline_us = now_us + tk->tm_left_us;
        tk->tm_state = TK_RUNNING;
        break;
    case TK_RUNNING:
        tk->tm_left_us = tk->tm_deadline_us - now_us;
        if (tk->tm_left_us < 0) {
            tk->tm_left_us = 0;
        }
        tk->tm_state = TK_PAUSED;
        break;
    case TK_RINGING:
        break;
    }
}

void tk_switch_mode(timekeeper_t *tk)
{
    tk->mode = (tk_mode_t)((tk->mode + 1) % TK_MODE_COUNT);
}

void tk_reset(timekeeper_t *tk, int64_t now_us)
{
    (void)now_us;
    if (tk->mode == TK_MODE_STOPWATCH) {
        tk->sw_state = TK_IDLE;
        tk->sw_accum_us = 0;
    } else if (tk->mode == TK_MODE_TIMER) {
        timer_to_idle(tk);
    }
}

bool tk_dismiss(timekeeper_t *tk)
{
    if (tk->tm_state != TK_RINGING) {
        return false;
    }
    timer_to_idle(tk);
    return true;
}

bool tk_set_preset(timekeeper_t *tk, int32_t seconds)
{
    if (tk->tm_state != TK_IDLE || seconds < 0 || seconds > TK_TIMER_MAX_S) {
        return false;
    }
    tk->tm_preset_s = seconds;
    tk->tm_left_us = (int64_t)seconds * 1000000;
    return true;
}

tk_event_t tk_tick(timekeeper_t *tk, int64_t now_us)
{
    if (tk->tm_state == TK_RUNNING && now_us >= tk->tm_deadline_us) {
        tk->tm_state = TK_RINGING;
        tk->tm_left_us = 0;
        tk->tm_ring_since_us = now_us;
        tk->mode = TK_MODE_TIMER;
        return TK_EVT_EXPIRED;
    }
    if (tk->tm_state == TK_RINGING && now_us - tk->tm_ring_since_us >= TK_RING_TIMEOUT_US) {
        timer_to_idle(tk);
        return TK_EVT_RING_TIMEOUT;
    }
    return TK_EVT_NONE;
}

int64_t tk_stopwatch_us(const timekeeper_t *tk, int64_t now_us)
{
    if (tk->sw_state == TK_RUNNING) {
        return tk->sw_accum_us + (now_us - tk->sw_started_us);
    }
    return tk->sw_accum_us;
}

int64_t tk_timer_left_us(const timekeeper_t *tk, int64_t now_us)
{
    if (tk->tm_state == TK_RUNNING) {
        int64_t left = tk->tm_deadline_us - now_us;
        return left > 0 ? left : 0;
    }
    return tk->tm_left_us;
}

bool tk_ringing(const timekeeper_t *tk)
{
    return tk->tm_state == TK_RINGING;
}

bool tk_any_running(const timekeeper_t *tk)
{
    return tk->sw_state == TK_RUNNING || tk->tm_state == TK_RUNNING || tk->tm_state == TK_RINGING;
}

void tk_format(int64_t us, bool countdown, bool force_hours, char *digits, int digits_len,
               char *tenths, int tenths_len)
{
    if (us < 0) {
        us = 0;
    }
    int64_t secs;
    int tenth = 0;
    if (countdown) {
        secs = (us + 999999) / 1000000; /* 0.2 s left still shows 0:01 */
    } else {
        secs = us / 1000000;
        tenth = (int)((us / 100000) % 10);
    }
    int64_t hours = secs / 3600;
    int mins = (int)((secs / 60) % 60);
    int s = (int)(secs % 60);
    if (hours > 99) {
        hours %= 100; /* a stopwatch left for days wraps rather than overflowing the screen */
    }
    if (hours > 0 || force_hours) {
        snprintf(digits, digits_len, "%d:%02d:%02d", (int)hours, mins, s);
        if (tenths_len > 0) {
            tenths[0] = '\0';
        }
    } else {
        snprintf(digits, digits_len, "%02d:%02d", mins, s);
        if (countdown) {
            if (tenths_len > 0) {
                tenths[0] = '\0';
            }
        } else {
            snprintf(tenths, tenths_len, "%d", tenth);
        }
    }
}
