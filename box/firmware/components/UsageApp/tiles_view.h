#pragma once
// Pages of large tiles behind the start page, two by two. A new app brings its own tile. LVGL only.
#include <stdbool.h>
#include <stddef.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *symbol, *title;               // must stay valid
    void (*open)(void *arg);
    void *arg;
    void (*status)(char *out, size_t n);      // one or two short lines, asked every second while in sight; may be NULL
    const char *(*icon)(void);                // a symbol that changes, shown in green; NULL = always "symbol"
} home_tile_t;

bool tiles_add(const home_tile_t *tile);      // before tiles_create; false = no room left
const home_tile_t *tiles_first(void);         // it is on the start page, not on the pages behind it; NULL = none
int tiles_pages(void);                        // 0 = nothing behind the start page
void tiles_create(lv_obj_t *parent);
void tiles_show(int page);                    // 1.. = that page of tiles, 0 = none (start page); moves the dots too
void tiles_tick(void);                        // update the status lines of the page in sight

#ifdef __cplusplus
}
#endif
