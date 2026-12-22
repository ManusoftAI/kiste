#pragma once
// List of servers to choose from. LVGL only.
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SERVER_ROWS 4

typedef struct {
    int id;
    char name[24], state[48];
    uint32_t color;           // of the state
    int place;                // PLACE_... from box_config.h
    bool active;
} server_row_t;

void server_view_create(lv_obj_t *screen, void (*pick)(int id));
void server_view_set(const server_row_t *rows, int n, const char *note);

#ifdef __cplusplus
}
#endif
