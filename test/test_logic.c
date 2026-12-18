/*
 * Host tests for the pure logic (no ESP-IDF):
 *   cc -std=c11 -Wall -Wextra -I../main test_logic.c ../main/timekeeper.c ../main/gesture.c -o build/test_logic && build/test_logic
 */
#include <stdio.h>
#include <string.h>

#include "gesture.h"
#include "timekeeper.h"

static int failures;

#define CHECK(cond) do { \
        if (!(cond)) { \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

#define MS(x) ((int64_t)(x) * 1000)
#define S(x)  ((int64_t)(x) * 1000000)

static void check_format(int64_t us, bool countdown, bool hours, const char *want_digits, const char *want_tenths)
{
    char d[16], t[4];
    tk_format(us, countdown, hours, d, sizeof(d), t, sizeof(t));
    if (strcmp(d, want_digits) != 0 || strcmp(t, want_tenths) != 0) {
        printf("FAIL format(%lld, %d, %d): got \"%s\" \"%s\", want \"%s\" \"%s\"\n",
               (long long)us, countdown, hours, d, t, want_digits, want_tenths);
        failures++;
    }
}

static void test_format(void)
{
    check_format(0, false, false, "00:00", "0");
    check_format(MS(1234), false, false, "00:01", "2");
    check_format(S(59 * 60 + 59) + MS(999), false, false, "59:59", "9");
    check_format(S(3600), false, false, "1:00:00", "");
    check_format(S(3600 * 100 + 5), false, false, "00:05", "0");        /* wraps after 99:59:59 */
    check_format(MS(4001), true, false, "00:05", "");                   /* a countdown rounds up */
    check_format(S(4), true, false, "00:04", "");
    check_format(0, true, false, "00:00", "");
    check_format(S(90), true, true, "0:01:30", "");
}

static void test_stopwatch(void)
{
    timekeeper_t tk;
    tk_init(&tk, 0);
    CHECK(tk.mode == TK_MODE_STOPWATCH);
    CHECK(tk.tm_preset_s == 300);                 /* a bad preset becomes 5 min */

    tk_press(&tk, S(10));
    CHECK(tk.sw_state == TK_RUNNING);
    CHECK(tk_stopwatch_us(&tk, S(13)) == S(3));
    tk_press(&tk, S(13));
    CHECK(tk.sw_state == TK_PAUSED);
    CHECK(tk_stopwatch_us(&tk, S(100)) == S(3));
    tk_press(&tk, S(100));
    CHECK(tk_stopwatch_us(&tk, S(102)) == S(5));
    tk_reset(&tk, S(102));
    CHECK(tk.sw_state == TK_IDLE && tk_stopwatch_us(&tk, S(200)) == 0);
}

static void test_timer(void)
{
    timekeeper_t tk;
    tk_init(&tk, 90);
    tk_switch_mode(&tk);
    CHECK(tk.mode == TK_MODE_TIMER);

    CHECK(tk_set_preset(&tk, 10));
    tk_press(&tk, S(0));
    CHECK(tk.tm_state == TK_RUNNING);
    CHECK(!tk_set_preset(&tk, 20));               /* only while idle */
    CHECK(tk_timer_left_us(&tk, S(4)) == S(6));
    tk_press(&tk, S(4));
    CHECK(tk.tm_state == TK_PAUSED);
    CHECK(tk_tick(&tk, S(50)) == TK_EVT_NONE);    /* paused: never expires */
    tk_press(&tk, S(50));
    CHECK(tk_tick(&tk, S(55)) == TK_EVT_NONE);
    CHECK(tk_tick(&tk, S(56)) == TK_EVT_EXPIRED);
    CHECK(tk_ringing(&tk));
    CHECK(tk_any_running(&tk));

    tk_press(&tk, S(57));                         /* the press dismisses, and does nothing else */
    CHECK(tk.tm_state == TK_IDLE);
    CHECK(tk_timer_left_us(&tk, S(57)) == S(10)); /* back to the set time */

    tk_press(&tk, S(60));
    CHECK(tk_tick(&tk, S(70)) == TK_EVT_EXPIRED);
    CHECK(tk_tick(&tk, S(129)) == TK_EVT_NONE);
    CHECK(tk_tick(&tk, S(130)) == TK_EVT_RING_TIMEOUT);
    CHECK(tk.tm_state == TK_IDLE);

    CHECK(tk_set_preset(&tk, 0));
    tk_press(&tk, S(200));
    CHECK(tk.tm_state == TK_IDLE);                /* nothing set: nothing to start */
    CHECK(!tk_set_preset(&tk, TK_TIMER_MAX_S + 1));
}

static void test_clocks_independent(void)
{
    timekeeper_t tk;
    tk_init(&tk, 5);
    tk_switch_mode(&tk);
    tk_press(&tk, S(0));                          /* timer running */
    tk_switch_mode(&tk);
    CHECK(tk.mode == TK_MODE_BEAN);
    tk_switch_mode(&tk);
    tk_press(&tk, S(1));                          /* stopwatch running too */
    CHECK(tk.mode == TK_MODE_STOPWATCH);
    CHECK(tk_tick(&tk, S(5)) == TK_EVT_EXPIRED);
    CHECK(tk.mode == TK_MODE_TIMER);              /* the alarm brings its clock to the front */
    CHECK(tk.sw_state == TK_RUNNING);
    CHECK(tk_stopwatch_us(&tk, S(6)) == S(5));
}

static void test_bean_mode(void)
{
    timekeeper_t tk;
    tk_init(&tk, 5);
    tk_switch_mode(&tk);
    tk_press(&tk, S(0));                          /* timer running */
    tk_switch_mode(&tk);
    CHECK(tk.mode == TK_MODE_BEAN);
    tk_press(&tk, S(1));                          /* PWR with Bean on screen: nothing */
    tk_reset(&tk, S(1));
    CHECK(tk.tm_state == TK_RUNNING && tk.sw_state == TK_IDLE);
    CHECK(tk_tick(&tk, S(5)) == TK_EVT_EXPIRED);
    CHECK(tk.mode == TK_MODE_TIMER);              /* the alarm takes the screen from Bean */
    tk_switch_mode(&tk);
    tk_press(&tk, S(6));                          /* ...and PWR still dismisses it */
    CHECK(tk.tm_state == TK_IDLE);
    tk_switch_mode(&tk);
    CHECK(tk.mode == TK_MODE_STOPWATCH);          /* Bean -> stopwatch closes the cycle */
}

/* Feed a pressed/released level, sampled every step_ms, and collect the events. */
static int run(gesture_t *g, int64_t *now, bool pressed, int ms, int step_ms, gs_event_t *out, int n)
{
    for (int t = 0; t < ms; t += step_ms) {
        gs_event_t e = gesture_update(g, pressed, *now);
        if (e != GS_NONE) {
            out[n++] = e;
        }
        *now += MS(step_ms);
    }
    return n;
}

static void test_gestures(void)
{
    gesture_t g;
    gs_event_t ev[8];
    int64_t now = S(1);
    int n;

    /* A single press: SINGLE at once, nothing after. */
    gesture_init(&g);
    n = run(&g, &now, true, 120, 20, ev, 0);
    CHECK(n == 1 && ev[0] == GS_SINGLE);
    n = run(&g, &now, false, 1000, 20, ev, n);
    CHECK(n == 2 && ev[1] == GS_SINGLE_DONE);
    CHECK(!gesture_busy(&g));

    /* SINGLE_DONE waits for the double gap after the release, no longer. */
    n = run(&g, &now, true, 100, 20, ev, 0);
    int64_t released = now;
    gs_event_t e = GS_NONE;
    while (e != GS_SINGLE_DONE && now - released < S(2)) {
        e = gesture_update(&g, false, now);
        now += MS(20);
    }
    CHECK(e == GS_SINGLE_DONE);
    CHECK(now - released > GS_DOUBLE_GAP_US && now - released <= GS_DOUBLE_GAP_US + MS(60));

    /* A double press: SINGLE, then DOUBLE on the second press. */
    n = run(&g, &now, true, 100, 20, ev, 0);
    n = run(&g, &now, false, 150, 20, ev, n);
    n = run(&g, &now, true, 100, 20, ev, n);
    n = run(&g, &now, false, 500, 20, ev, n);
    CHECK(n == 2 && ev[0] == GS_SINGLE && ev[1] == GS_DOUBLE);

    /* Two presses too far apart are two singles. */
    n = run(&g, &now, true, 100, 20, ev, 0);
    n = run(&g, &now, false, 500, 20, ev, n);
    n = run(&g, &now, true, 100, 20, ev, n);
    n = run(&g, &now, false, 500, 20, ev, n);
    CHECK(n == 4 && ev[0] == GS_SINGLE && ev[1] == GS_SINGLE_DONE && ev[2] == GS_SINGLE &&
          ev[3] == GS_SINGLE_DONE);

    /* A hold: SINGLE, then LONG once, and the release starts no double. */
    n = run(&g, &now, true, 2000, 20, ev, 0);
    n = run(&g, &now, false, 100, 20, ev, n);
    n = run(&g, &now, true, 100, 20, ev, n);
    n = run(&g, &now, false, 500, 20, ev, n);
    CHECK(n == 4 && ev[0] == GS_SINGLE && ev[1] == GS_LONG && ev[2] == GS_SINGLE &&
          ev[3] == GS_SINGLE_DONE);           /* a hold never reports SINGLE_DONE */

    /* Contact bounce (a 10 ms gap) is not a second press. */
    n = run(&g, &now, true, 60, 10, ev, 0);
    n = run(&g, &now, false, 10, 10, ev, n);
    n = run(&g, &now, true, 60, 10, ev, n);
    n = run(&g, &now, false, 600, 10, ev, n);
    CHECK(n == 2 && ev[0] == GS_SINGLE && ev[1] == GS_SINGLE_DONE);

    /* At the display-off poll rate (50 ms) a double press is still seen. */
    n = run(&g, &now, true, 100, 50, ev, 0);
    n = run(&g, &now, false, 200, 50, ev, n);
    n = run(&g, &now, true, 100, 50, ev, n);
    n = run(&g, &now, false, 600, 50, ev, n);
    CHECK(n == 2 && ev[0] == GS_SINGLE && ev[1] == GS_DOUBLE);
}

int main(void)
{
    test_format();
    test_stopwatch();
    test_timer();
    test_clocks_independent();
    test_bean_mode();
    test_gestures();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all logic tests passed\n");
    return 0;
}
