#pragma once
// The building blocks of all screens. How they look comes from the design, see ui_theme.h.
#include <stdbool.h>
#include "lvgl.h"
#include "ui_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

// Where a server is, as a symbol; place: PLACE_... from box_config.h
const char *ui_place_symbol(int place);

typedef struct {
    lv_obj_t *arc;
    lv_obj_t *tick_bg;  // mark for the time: edge in the colour of the ground ...
    lv_obj_t *tick;     // ... and line (NULL = without a mark)
    lv_point_precise_t pts[2];
    int cx, cy, size, width;
    uint32_t color;
} ui_ring_t;

// Ground of the design, with its decoration
void ui_set_background(lv_obj_t *obj);

// Card without shadow
void ui_card(lv_obj_t *obj, int radius);
int ui_radius(int radius);                                   // 0 in a design with square corners
void ui_line(lv_obj_t *obj, lv_style_selector_t part);       // the line around a card, if the design has one

// Ring with centre (cx, cy) in the parent. size = outer diameter, width = width of the ring, which = 0 or 1 (colour)
void ui_ring_create(ui_ring_t *r, lv_obj_t *parent, int cx, int cy, int size, int width,
                    int which, bool with_tick);

// used: 0..1 (<0 = unknown), elapsed: 0..1 share of the time (<0 = hide the mark), alarm: in the colour for bad
void ui_ring_set(ui_ring_t *r, float used, float elapsed, bool alarm);

// The voice as a wave. It moves by itself between two levels (0..100), and rests while it is not visible
lv_obj_t *ui_wave_create(lv_obj_t *parent, int w, int h, bool big, bool speaking);
void ui_wave_level(lv_obj_t *wave, int level);

lv_obj_t *ui_think_create(lv_obj_t *parent);                 // 260 x 110, moves while visible
lv_obj_t *ui_more_create(lv_obj_t *parent);                  // 120 x 40, the same small, with three dots in every design: more is to come
void ui_wave_look(lv_obj_t *wave, ui_look_t look);           // its colours; asking has those of the design
// The large round button, with the symbol of what it does. The object is a bit larger than size, for the ring around it: align it by its centre
lv_obj_t *ui_ball_create(lv_obj_t *parent, int size);
void ui_ball_look(lv_obj_t *ball, ui_look_t look);
void ui_ball_word(lv_obj_t *ball, const char *word);         // small, below its symbol. "" = none
void ui_accent(lv_obj_t *obj);                               // colour of the button to talk, also while pressed
void ui_accent_look(lv_obj_t *obj, ui_look_t look);
uint32_t ui_look_color(ui_look_t look);                      // one colour for it, for something small
const char *ui_look_symbol(ui_look_t look);
lv_obj_t *ui_icon_create(lv_obj_t *parent, const char *symbol, int index, int size);   // symbol of a card, the label is its child 0

#ifdef __cplusplus
}
#endif
