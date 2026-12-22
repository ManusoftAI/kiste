#pragma once
// Everything the finger did since LVGL last asked, in order. LVGL only asks between two drawings: a quick swipe over
// something expensive to draw was over by then, only its first point was known, and that is a tap. Tests: tests/box
#include <stdbool.h>
#include <stdint.h>

#define TOUCH_QUEUE 64
#define TOUCH_STALE_MS 1000   // older touches are dropped: LVGL was paused, the finger touched a dark screen

typedef struct {
    int16_t x, y;
    bool down, first;
    uint32_t ms;
} touch_point_t;

typedef struct {
    touch_point_t q[TOUCH_QUEUE];
    unsigned in, out;
    bool down, ignore;        // writer
    touch_point_t last;
    bool skip;                // reader
    touch_point_t now;
} touch_queue_t;

static inline void touch_put(touch_queue_t *t, bool down, int x, int y, uint32_t ms)
{
    const unsigned n = t->in - t->out;
    if (!down) {
        if (t->down && !t->ignore) t->q[t->in++ % TOUCH_QUEUE] = (touch_point_t){t->last.x, t->last.y, false, false, ms};
        t->down = false;
        return;
    }
    const bool first = !t->down;
    t->down = true;
    if (first) t->ignore = n > TOUCH_QUEUE - 4;
    if (t->ignore) return;
    t->last = (touch_point_t){(int16_t)x, (int16_t)y, true, first, ms};
    if (n >= TOUCH_QUEUE - 2) t->in--;   // full: the newest movement replaces the one before, the release still fits
    t->q[t->in++ % TOUCH_QUEUE] = t->last;
}

// The next point. *fresh: it is new, not just the last one again. Returns true if there are more.
static inline bool touch_get(touch_queue_t *t, uint32_t now, touch_point_t *p, bool *fresh)
{
    *fresh = false;
    while (t->in != t->out && !*fresh) {
        const touch_point_t e = t->q[t->out++ % TOUCH_QUEUE];
        if (e.first) t->skip = now - e.ms > TOUCH_STALE_MS;
        if (!t->skip) {
            t->now = e;
            *fresh = true;
        } else if (!e.down) {
            t->skip = false;
        }
    }
    *p = t->now;
    return t->in != t->out;
}
