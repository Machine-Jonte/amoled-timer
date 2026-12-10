/*
 * The hardware around the timer: the two buttons, the AXP2101 power chip, the
 * AMOLED panel with its touch layer, and the CPU's power management.
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "lvgl.h"

/* I2C, the IO expander (PWR is read there), BOOT, the AXP2101. Call first. */
esp_err_t board_init(void);

/* Panel, touch and the LVGL task. Returns the LVGL display, or NULL. */
lv_display_t *board_display_start(void);

/* PWR (AXP2101 key, read through the TCA9554's P4) and BOOT (GPIO0). */
bool board_pwr_pressed(void);
bool board_boot_pressed(void);

/* A finger on the screen, read from the touch chip. Only while the display is off. */
bool board_touch_pressed(void);

/*
 * Display off: LVGL paused, brightness 0, panel in deep standby, the CPU slowed
 * and (CONFIG_TIMER_LIGHT_SLEEP) light-sleeping between button polls.
 * Display on undoes all that and redraws the whole screen. `why` goes into the
 * log line ("display on: touch").
 * Call from one task only, never while holding the LVGL lock.
 */
void board_display_set(bool on, const char *why);
bool board_display_is_on(void);

/* Battery charge from the AXP2101's gauge; false when no battery is found. */
bool board_battery(int *percent, bool *charging);

/* Take and give back the LVGL lock. */
bool board_lock(void);
void board_unlock(void);
