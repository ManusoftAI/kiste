#pragma once
// The switch on the start page: ask, dictate, meeting. A second tap on the chosen one opens what is behind it: the ways to ask (the kids mode),
// or the computers a dictation can go to. The same as in the app for the computer, client/desktop/ui/modes.js. LVGL only.
#include <stdbool.h>
#include "box_ui.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// bottom: where the next button begins, down to there a tap is meant for the switch. As the last one: the choice lies on top
void modes_create(lv_obj_t *parent, int y, int bottom, bool meeting, void (*pick)(ui_look_t look));
void modes_set(ui_look_t now);
// The computers behind "dictate", none = nothing to choose. at: the chosen one. Can be called again and again
void modes_goals(const char *const *names, int n, int at, void (*pick)(int i));
#define MODES_ROWS 8
void modes_choose(bool open);
bool modes_choosing(void);
ui_look_t modes_beside(ui_look_t now, int step, bool meeting);   // step 1 or -1. The same one: there is none

#ifdef __cplusplus
}
#endif
