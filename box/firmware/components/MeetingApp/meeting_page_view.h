#pragma once
// Screen of one meeting: what it is, and the button to talk about it. LVGL only.
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *title, *when, *state, *note;   // note: what the button is good for, or why there is none
    uint32_t color;                            // of the state
    bool talk;                                 // the button is there
} meeting_page_t;

void meeting_page_view_create(lv_obj_t *screen, void (*talk)(void));
void meeting_page_view_set(const meeting_page_t *p);

#ifdef __cplusplus
}
#endif
