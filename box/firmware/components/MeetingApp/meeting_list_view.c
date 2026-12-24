#include "meeting_list_view.h"

#include <string.h>
#include "box_lang.h"
#include "box_ui.h"

#define ROW 88

static lv_obj_t *s_list;
static void (*s_open)(int row);

static void row_cb(lv_event_t *e) { s_open((int)(intptr_t)lv_event_get_user_data(e)); }

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    return l;
}

void meeting_list_view_create(lv_obj_t *screen, void (*open)(int row))
{
    s_open = open;
    ui_set_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(text(screen, ui_font(28), UI_FG, tr("Recordings")), 26, 20);
    s_list = lv_obj_create(screen);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_pos(s_list, 0, 66);
    lv_obj_set_size(s_list, 480, 414);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_bottom(s_list, 24, 0);
}

void meeting_list_view_set(const meeting_row_t *rows, int n, const char *note)
{
    const int32_t at = lv_obj_get_scroll_y(s_list);
    lv_obj_clean(s_list);
    for (int i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_create(s_list);
        lv_obj_set_pos(c, 24, i * ROW);
        lv_obj_set_size(c, 432, ROW - 10);
        ui_card(c, 22);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(c, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_align(ui_icon_create(c, rows[i].symbol, i, 48), LV_ALIGN_LEFT_MID, 14, 0);
        lv_obj_t *l = text(c, ui_font(16), UI_DIM, rows[i].length);
        lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -18, 18);
        lv_obj_update_layout(l);
        lv_obj_t *t = text(c, ui_font(24), UI_FG, rows[i].title);
        lv_obj_set_size(t, 328 - lv_obj_get_width(l), lv_font_get_line_height(ui_font(24)));
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(t, 76, 11);
        lv_obj_t *s = text(c, ui_font(16), rows[i].color, rows[i].state);
        lv_obj_set_size(s, 340, lv_font_get_line_height(ui_font(16)));
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(s, 76, 45);
    }
    lv_obj_t *l = text(s_list, ui_font(n ? 16 : 20), UI_DIM, note);
    lv_obj_set_width(l, 420);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, n ? n * ROW + 6 : 130);
    lv_obj_scroll_to_y(s_list, at, LV_ANIM_OFF);
}
