#pragma once
// Screen of the meeting app. LVGL only.
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool recording, working;   // working: starting or saving, nothing to tap
    bool saved;                // just ended well: says so in large letters
    bool dark;                 // the display is dimmed: only a red dot and the time
    uint32_t seconds;
    uint32_t key_ms;           // so long the side key has been held, 0 = not pressed. It stops like the button
    int level, battery;        // 0..100, battery -1 = unknown
    const char *note;          // below the button
    bool bad;                  // the note says that something went wrong
} meeting_view_t;

#define MEETING_HOLD_MS 2000   // so long the button or the key has to be held to stop: nobody ends a meeting by accident

void meeting_view_create(lv_obj_t *screen, void (*start)(void), void (*stop)(void), void (*list)(void));
void meeting_view_set(const meeting_view_t *v);   // every 100 ms, it also counts how long the button is held
void meeting_time(char *out, size_t n, uint32_t seconds);   // 4:05 or 1:04:05

#ifdef __cplusplus
}
#endif
