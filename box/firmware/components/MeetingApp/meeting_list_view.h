#pragma once
// Screen with the list of meetings. LVGL only.
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char title[96], length[16], state[128];
    uint32_t color;             // of the state
    const char *symbol;
} meeting_row_t;

void meeting_list_view_create(lv_obj_t *screen, void (*open)(int row));
void meeting_list_view_set(const meeting_row_t *rows, int n, const char *note);   // note: below the last one, or alone

#ifdef __cplusplus
}
#endif
