/*
 * The microphone (ES7210 on the shared I2S bus) as three smoothed levels for
 * Bean: the whole sound, below and above about 500 Hz, each 0..1 above the
 * room's own noise. Open only while Bean is on screen.
 */
#pragma once

#include <stdbool.h>

#include "bean.h"

/* Opens the mic and starts listening (false: no mic, the levels stay 0). */
bool mic_start(void);

/* Stops listening and closes the mic; returns once it is closed. */
void mic_stop(void);

/* The latest levels. */
void mic_get(bean_sound_t *out);
