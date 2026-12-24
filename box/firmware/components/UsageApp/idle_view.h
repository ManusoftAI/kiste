#pragma once
// Idle picture: "kiste" on black with time and battery while the start screen or the voice app is dimmed. Only LVGL.
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void idle_view_create(lv_obj_t *parent);
bool idle_view_visible(void);
void idle_view_show(bool show);
// Every 100 ms while visible: the dot of the i breathes, the picture moves a bit every 5 s (against burn-in)
void idle_view_tick(void);
void idle_view_set(const char *time, const char *battery, bool battery_low, const char *note);

#ifdef __cplusplus
}
#endif
