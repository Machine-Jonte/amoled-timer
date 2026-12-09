/*
 * The alarm sound: the board has no buzzer or vibration motor, so the ES8311
 * codec plays a beep pattern through the on-board speaker.
 */
#pragma once

#include <stdbool.h>

/* Set up the codec and the beeper task; false if there is no codec. */
bool beeper_init(void);
/* Start / stop the repeating alarm pattern. Safe to call from any task. */
void beeper_alarm(bool on);
