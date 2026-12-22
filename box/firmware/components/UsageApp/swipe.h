#pragma once
// What did the finger do between touching and leaving the screen? About 9 pixels are a millimetre.
#include <stdlib.h>

typedef enum { TOUCH_TAP, TOUCH_LEFT, TOUCH_RIGHT, TOUCH_NOTHING } touch_t;

static inline touch_t touch_kind(int dx, int dy)
{
    if (abs(dx) <= 24 && abs(dy) <= 24) return TOUCH_TAP;
    if (abs(dx) >= 36 && abs(dx) > abs(dy)) return dx < 0 ? TOUCH_LEFT : TOUCH_RIGHT;
    return TOUCH_NOTHING;   // neither: better do nothing than open an app nobody wanted
}
