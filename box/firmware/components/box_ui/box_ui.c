// Flat look of the box, see box_ui.h
#include "box_ui.h"
#include <math.h>

int ui_radius(int radius) { return ui_theme()->round ? radius : 0; }

void ui_line(lv_obj_t *obj, lv_style_selector_t part)   // an outline inside the edge: a border would move what is in the card
{
    lv_obj_set_style_outline_width(obj, ui_theme()->border, part);
    lv_obj_set_style_outline_pad(obj, -ui_theme()->border, part);
    lv_obj_set_style_outline_color(obj, lv_color_hex(ui_theme()->line), part);
}

void ui_card(lv_obj_t *obj, int radius)
{
    lv_obj_set_style_radius(obj, ui_radius(radius), 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(UI_CARD), 0);
    ui_line(obj, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

const char *ui_place_symbol(int place)   // FontAwesome, see box/fonts.sh
{
    static const char *const symbols[] = {"\xEF\x88\xB3" /* server */, LV_SYMBOL_HOME, "\xEF\x86\xAD" /* building */, "\xEF\x83\x82" /* cloud */};
    return symbols[place > 0 && place < 4 ? place : 0];
}

static lv_obj_t *make_line(lv_obj_t *parent, lv_point_precise_t *pts, int width, lv_color_t color)
{
    lv_obj_t *l = lv_line_create(parent);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_pos(l, 0, 0);
    lv_line_set_points(l, pts, 2);
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_color(l, color, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

void ui_ring_create(ui_ring_t *r, lv_obj_t *parent, int cx, int cy, int size, int width,
                    int which, bool with_tick)
{
    r->cx = cx;
    r->cy = cy;
    r->size = size;
    r->width = width;
    r->color = ui_theme()->ring[which & 1];

    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(a, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(a, size, size);
    lv_obj_set_pos(a, cx - size / 2, cy - size / 2);
    lv_obj_set_style_pad_all(a, 0, 0);
    lv_arc_set_rotation(a, 270);
    lv_arc_set_bg_angles(a, 0, 360);
    lv_arc_set_range(a, 0, 1000);
    lv_arc_set_value(a, 0);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, ui_theme()->round, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_mix(lv_color_hex(r->color), lv_color_hex(UI_CARD), LV_OPA_20), LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(r->color), LV_PART_INDICATOR);
    r->arc = a;

    r->tick_bg = r->tick = NULL;
    if (with_tick) {
        r->pts[0].x = r->pts[0].y = r->pts[1].x = r->pts[1].y = 0;
        r->tick_bg = make_line(parent, r->pts, 5, lv_color_hex(UI_BG));
        r->tick = make_line(parent, r->pts, 2, lv_color_hex(UI_FG));
    }
}

void ui_ring_set(ui_ring_t *r, float used, float elapsed, bool alarm)
{
    int v = used < 0 ? 0 : (int)(used * 1000.0f + 0.5f);
    if (v > 1000) v = 1000;
    lv_arc_set_value(r->arc, v);
    lv_obj_set_style_arc_color(r->arc, lv_color_hex(alarm ? UI_BAD : r->color), LV_PART_INDICATOR);
    if (!r->tick) return;
    if (elapsed < 0) {
        lv_obj_add_flag(r->tick_bg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(r->tick, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (elapsed > 1) elapsed = 1;
    // mark across the ring, clockwise from 12 o'clock
    float a = (-90.0f + 360.0f * elapsed) * (float)M_PI / 180.0f;
    float rc = (r->size - r->width) / 2.0f;
    float r0 = rc - r->width / 2.0f, r1 = rc + r->width / 2.0f;
    r->pts[0].x = r->cx + r0 * cosf(a);
    r->pts[0].y = r->cy + r0 * sinf(a);
    r->pts[1].x = r->cx + r1 * cosf(a);
    r->pts[1].y = r->cy + r1 * sinf(a);
    lv_line_set_points(r->tick_bg, r->pts, 2);
    lv_line_set_points(r->tick, r->pts, 2);
    lv_obj_remove_flag(r->tick_bg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(r->tick, LV_OBJ_FLAG_HIDDEN);
}
