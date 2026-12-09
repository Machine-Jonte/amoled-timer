/*
 * The controller: polls the buttons, drives the timekeeper, the screen, the
 * alarm and the display's power, and keeps the timer's set time in NVS.
 */
#pragma once

/* Bring the board up and start the control task. */
void app_start(void);
