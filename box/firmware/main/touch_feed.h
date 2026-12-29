#pragma once
// Reads the touch chip in a task of its own, so that no movement is lost while LVGL is drawing (see touch_queue.h)
#include "esp_lcd_touch.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_indev_t *touch_feed_register(lv_display_t *display, esp_lcd_touch_handle_t touch);   // NULL = failed. Without a chip (touch NULL) nothing is ever pressed

#ifdef __cplusplus
}
#endif
