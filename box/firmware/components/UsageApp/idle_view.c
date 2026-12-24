#include "idle_view.h"
#include <string.h>
#include "box_ui.h"

LV_IMAGE_DECLARE(img_boot_kiste);   // main/assets, 336x136, without the dot of the i

#define W 336
#define H 276
#define BREATH_TICKS 22             // 2.2 s there and back, as at the start
#define SHIFT_TICKS 50

static lv_obj_t *s_view, *s_group, *s_dot, *s_time, *s_bat, *s_note;
static uint32_t s_tick;

static lv_obj_t *line(const lv_font_t *font, int y)
{
    lv_obj_t *l = lv_label_create(s_group);
    lv_obj_set_width(l, W);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(ui_theme()->logo), 0);
    lv_obj_set_pos(l, 0, y);
    lv_label_set_text(l, "");
    return l;
}

void idle_view_create(lv_obj_t *parent)
{
    if (s_view) lv_obj_delete(s_view);   // another design
    s_view = lv_obj_create(parent);
    lv_obj_remove_style_all(s_view);
    lv_obj_set_size(s_view, 480, 480);
    lv_obj_set_style_bg_color(s_view, lv_color_black(), 0);   // in every design: it is on for hours
    lv_obj_set_style_bg_opa(s_view, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_view, LV_OBJ_FLAG_SCROLLABLE);   // can still be tapped: the first touch only wakes
    lv_obj_add_flag(s_view, LV_OBJ_FLAG_HIDDEN);

    s_group = lv_obj_create(s_view);
    lv_obj_remove_style_all(s_group);
    lv_obj_set_size(s_group, W, H);
    lv_obj_remove_flag(s_group, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_group, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(s_group);

    lv_obj_t *img = lv_image_create(s_group);
    lv_image_set_src(img, &img_boot_kiste);
    lv_obj_set_style_image_recolor(img, lv_color_hex(ui_theme()->logo), 0);   // only a shape (A8)
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_pos(img, 0, 0);
    s_dot = lv_obj_create(s_group);   // same position as the boot picture in main.cpp
    lv_obj_remove_style_all(s_dot);
    lv_obj_set_size(s_dot, 24, 24);
    lv_obj_set_style_radius(s_dot, ui_radius(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_color(s_dot, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_bg_opa(s_dot, LV_OPA_COVER, 0);
    lv_obj_set_pos(s_dot, 14 + 80 - 12, 124 - 100 - 12);
    lv_obj_remove_flag(s_dot, LV_OBJ_FLAG_CLICKABLE);

    s_time = line(ui_font(40), 154)   /* large: with low brightness 28/20 could not be read */;
    s_bat = line(ui_font(28), 206);
    s_note = line(ui_font(20), 248);
}

bool idle_view_visible(void) { return s_view && !lv_obj_has_flag(s_view, LV_OBJ_FLAG_HIDDEN); }

void idle_view_show(bool show)
{
    if (!s_view) return;
    // Above everything in the layer, also what came to the front in the meantime
    if (show && lv_obj_get_index(s_view) != (int32_t)lv_obj_get_child_count(lv_obj_get_parent(s_view)) - 1) lv_obj_move_foreground(s_view);
    if (show == idle_view_visible()) return;
    if (show) lv_obj_remove_flag(s_view, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_view, LV_OBJ_FLAG_HIDDEN);
}

void idle_view_tick(void)
{
    if (!idle_view_visible()) return;
    s_tick++;
    const int p = (int)(s_tick % BREATH_TICKS), half = BREATH_TICKS / 2;
    const int up = p < half ? p : BREATH_TICKS - p;   // 0..half..0
    lv_obj_set_style_bg_opa(s_dot, (lv_opa_t)(LV_OPA_COVER - (LV_OPA_COVER - LV_OPA_40) * up / half), 0);
    if (s_tick % SHIFT_TICKS == 0) {
        static const int8_t at[][2] = {{0, 0}, {14, -10}, {22, 12}, {6, 24}, {-14, 14}, {-24, -8}, {-10, -24}, {10, -20}};
        const int k = (int)(s_tick / SHIFT_TICKS % (sizeof(at) / sizeof(at[0])));
        lv_obj_align(s_group, LV_ALIGN_CENTER, at[k][0], at[k][1]);
    }
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t) != 0) lv_label_set_text(l, t);
}

void idle_view_set(const char *time, const char *battery, bool battery_low, const char *note)
{
    if (!s_view) return;
    set_text(s_time, time);
    set_text(s_bat, battery);
    lv_obj_set_style_text_color(s_bat, battery_low ? lv_color_hex(UI_BAD) : lv_color_hex(ui_theme()->logo), 0);
    set_text(s_note, note);
}
