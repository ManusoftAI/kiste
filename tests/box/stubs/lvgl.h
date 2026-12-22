#pragma once
// Only what ui_theme.h needs
#include <stdint.h>
typedef struct { int size; } lv_font_t;
typedef struct { int w; } lv_image_dsc_t;
#define LV_FONT_DECLARE(x) const lv_font_t x = {0}
#define LV_IMAGE_DECLARE(x) const lv_image_dsc_t x = {0}
