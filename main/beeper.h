/*
 * The alarm sound: the board has no buzzer or vibration motor, so the ES8311
 * codec plays a beep pattern through the on-board speaker.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Set up the codec and the beeper task; false if there is no codec. */
bool beeper_init(void);
/* Start / stop the repeating alarm pattern. Safe to call from any task. */
void beeper_alarm(bool on);
/*
 * Plays 16-bit mono PCM once, in the calling task, while *go stays true;
 * *played follows the samples handed to the speaker. False if the speaker is
 * missing or busy with the alarm, or *go stopped it early.
 */
bool beeper_say(const int16_t *pcm, int n, int rate, volatile int *played, const volatile bool *go);
