#include "gesture.h"

void gesture_init(gesture_t *g)
{
    *g = (gesture_t) { .phase = GS_PHASE_IDLE };
}

static bool is_down(const gesture_t *g)
{
    return g->phase == GS_PHASE_FIRST_DOWN || g->phase == GS_PHASE_SECOND_DOWN;
}

gs_event_t gesture_update(gesture_t *g, bool pressed, int64_t now_us)
{
    /* Debounce: a press counts at once, a release only once it has lasted. */
    bool press_edge = false;
    bool release_edge = false;
    if (pressed) {
        g->raw_up_since = 0;
        press_edge = !is_down(g);
    } else if (is_down(g)) {
        if (g->raw_up_since == 0) {
            g->raw_up_since = now_us;
        }
        if (now_us - g->raw_up_since >= GS_RELEASE_MIN_US) {
            release_edge = true;
        }
    }

    if (g->phase == GS_PHASE_WAIT_SECOND && now_us - g->released_at > GS_DOUBLE_GAP_US) {
        /* A press arriving in this same poll is seen as a new press next poll. */
        g->phase = GS_PHASE_IDLE;
        return GS_SINGLE_DONE;
    }

    switch (g->phase) {
    case GS_PHASE_IDLE:
        if (press_edge) {
            g->phase = GS_PHASE_FIRST_DOWN;
            g->pressed_at = now_us;
            g->long_sent = false;
            return GS_SINGLE;
        }
        break;
    case GS_PHASE_FIRST_DOWN:
        if (release_edge) {
            if (g->long_sent) {
                g->phase = GS_PHASE_IDLE;
            } else {
                g->phase = GS_PHASE_WAIT_SECOND;
                g->released_at = g->raw_up_since;
            }
            g->raw_up_since = 0;
        } else if (!g->long_sent && now_us - g->pressed_at >= GS_LONG_US) {
            g->long_sent = true;
            return GS_LONG;
        }
        break;
    case GS_PHASE_WAIT_SECOND:
        if (press_edge) {
            g->phase = GS_PHASE_SECOND_DOWN;
            return GS_DOUBLE;
        }
        break;
    case GS_PHASE_SECOND_DOWN:
        if (release_edge) {
            g->phase = GS_PHASE_IDLE;
            g->raw_up_since = 0;
        }
        break;
    }
    return GS_NONE;
}

bool gesture_busy(const gesture_t *g)
{
    return g->phase != GS_PHASE_IDLE;
}
