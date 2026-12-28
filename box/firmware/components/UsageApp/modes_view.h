#pragma once
// The switch on the start page: ask, dictate, meeting. Another way to ask (the kids mode) is behind the first one: a second tap on it
// opens the choice. The same as in the app for the computer, client/desktop/ui/modes.js. LVGL only.
#include <stdbool.h>
#include "box_ui.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void modes_create(lv_obj_t *parent, int y, bool meeting, void (*pick)(ui_look_t look));   // as the last one: the choice lies on top
void modes_set(ui_look_t now);
void modes_choose(bool open);
bool modes_choosing(void);
ui_look_t modes_beside(ui_look_t now, int step, bool meeting);   // step 1 or -1. The same one: there is none

#ifdef __cplusplus
}
#endif
