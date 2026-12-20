/*
 * Bean's reply, baked into the firmware (main/bean_voice.c, or
 * main/bean_voice_christmas.c while BEAN_CHRISTMAS is on; both made by
 * tools/bean_voice/make_voice.py): 16 kHz mono PCM, and for every 20 ms of it
 * the level, low and high (0..255) that move the membrane while Bean speaks.
 */
#pragma once

#include <stdint.h>

#include "christmas.h"

#define BEAN_VOICE_RATE  16000
#define BEAN_VOICE_FRAME (BEAN_VOICE_RATE / 50)

extern const int bean_voice_len;
extern const int bean_voice_frames;
extern const int16_t bean_voice_pcm[];
extern const uint8_t bean_voice_env[][3];
