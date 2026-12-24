// Kiste: saving power. Dim the display/switch it off, PWR key, deep sleep.
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BOX_SCREEN_ON = 0,
    BOX_SCREEN_DIM,
    BOX_SCREEN_OFF,
} box_screen_t;

/** Starts the monitoring; call it when the user interface is up. */
// At the very beginning of app_main: releases the pins held in deep sleep (amplifier, touch reset)
// and remembers whether the side key woke the box (then box_power_woke_by_key(): start dark).
void box_power_release_sleep_holds(void);

void box_power_start(void);

// Start screen: it registers here, the BOOT key calls box_power_go_home().
void box_power_set_home_cb(void (*cb)(void));
void box_power_go_home(void);

/** Asks "busy right now?" (recording, answer ...): while true, the display stays bright. */
void box_power_set_busy_cb(bool (*cb)(void));
// true = delay deep sleep (stay awake in the dark), e.g. while recordings wait to be sent
void box_power_set_hold_cb(bool (*cb)(void));

/** cb runs when the display goes off: panel is dark already, LVGL lock held. Keep it short. */
void box_power_set_off_cb(void (*cb)(void));

/** Wakes the display (from any state) and counts as use. true = it was off. */
bool box_power_wake(void);

/** If the display is off, it stays off during the next answer (only gong + sound), until PWR or the side key is pressed. */
void box_power_keep_dark(void);

/** Charging current in mA (read from the AXP2101), -1 = unknown. */
int box_power_charge_ma(void);

/** Dimmed: other brightness than usual (never brighter than set). Call under the LVGL lock; counts until waking up. */
void box_power_dim_level(int percent);

box_screen_t box_power_screen(void);

/** true if the side key woke the box from deep sleep. */
bool box_power_woke_by_key(void);

/** Woken by the side key or by the alarm: nothing on the display. */
bool box_power_starts_dark(void);

/** Asked before deep sleep: in how many seconds should the box wake up by itself? 0 = not at all. */
void box_power_set_alarm_cb(int (*cb)(void));

/** The alarm woke the box, and nobody has used it since. It stays dark, reads nothing out, loads no update, and goes back to
    sleep after a minute, or as soon as box_power_alone_done() says that there is nothing left to do. */
bool box_power_alone(void);
void box_power_alone_done(void);
void box_power_somebody(void);   // somebody is there after all: from now on everything as usual

#ifdef __cplusplus
}
#endif
