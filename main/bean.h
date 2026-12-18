/*
 * Bean, drawn by hand: AppFold's coral bean in the middle of the round screen,
 * breathing, blinking, and a soft coral membrane around the edge that bulges
 * and ripples with the sound. Pure C (no ESP-IDF, no LVGL) so the host preview
 * (tools/bean_preview) renders the very same pixels.
 *
 * A frame: bean_frame() sets the shape for time t and the sound, then the
 * caller walks the screen in strips: bean_spans() says which parts of a strip
 * can change (the membrane ring and the box around the bean; the black in
 * between stays black), and bean_render() fills one such rectangle with
 * byte-swapped RGB565, ready for the panel.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BEAN_SIZE 466

/* The sound, each 0..1: the whole level, below and above about 500 Hz. */
typedef struct {
    float level;
    float low;
    float high;
} bean_sound_t;

/* What Bean is doing: listening to the room, thinking, or speaking its reply. */
typedef enum {
    BEAN_LISTEN,
    BEAN_THINK,
    BEAN_SPEAK,
} bean_pose_t;

/* Builds the tables (about 220 KB from `alloc`, which may be slow memory). */
bool bean_init(void *(*alloc)(size_t));

/*
 * The shape at t seconds, moved by the sound (call at a steady rate): the
 * room's while listening, Bean's own voice while speaking.
 */
void bean_frame(float t, const bean_sound_t *sound, bean_pose_t pose);

/*
 * The parts of rows [y0, y1) that this frame (or the one before) draws, as
 * x ranges [x0[i], x1[i]) on even pixels. `full` gives whole rows, for the
 * first frame. Returns the count (at most 3).
 */
int bean_spans(int y0, int y1, bool full, int16_t *x0, int16_t *x1);

/* Fills `out` with the rectangle [x0, x1) x [y0, y1), row by row. */
void bean_render(int x0, int y0, int x1, int y1, uint16_t *out);
