#include "server_view.h"
#include "box_lang.h"

#include "box_ui.h"

static struct { lv_obj_t *card, *name, *state, *check, *place; int id; } s_row[SERVER_ROWS];
static lv_obj_t *s_note;
static void (*s_pick)(int id);

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    return l;
}

static void clicked(lv_event_t *e)
{
    s_pick(s_row[(intptr_t)lv_event_get_user_data(e)].id);
}

void server_view_create(lv_obj_t *screen, void (*pick)(int id))
{
    s_pick = pick;
    ui_set_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(text(screen, ui_font(28), UI_FG, tr("Server")), 26, 20);
    for (int i = 0; i < SERVER_ROWS; i++) {
        lv_obj_t *c = s_row[i].card = lv_obj_create(screen);
        lv_obj_set_pos(c, 24, 66 + i * 88);
        lv_obj_set_size(c, 432, 78);
        ui_card(c, 22);
        lv_obj_add_flag(c, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN));
        lv_obj_set_style_bg_color(c, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(c, clicked, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_row[i].name = text(c, ui_font(24), UI_FG, "");
        lv_obj_set_size(s_row[i].name, 288, lv_font_get_line_height(ui_font(24)));
        lv_label_set_long_mode(s_row[i].name, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(s_row[i].name, 76, 11);
        lv_obj_t *icon = ui_icon_create(c, "", i, 48);
        lv_obj_align(icon, LV_ALIGN_LEFT_MID, 14, 0);
        s_row[i].place = lv_obj_get_child(icon, 0);
        s_row[i].state = text(c, ui_font(16), UI_DIM, "");
        lv_obj_set_pos(s_row[i].state, 76, 45);
        s_row[i].check = text(c, ui_font(24), UI_ACCENT, LV_SYMBOL_OK);
        lv_obj_align(s_row[i].check, LV_ALIGN_RIGHT_MID, -22, 0);
    }
    s_note = text(screen, ui_font(16), UI_DIM, "");
    lv_obj_set_width(s_note, 420);
    lv_obj_set_style_text_align(s_note, LV_TEXT_ALIGN_CENTER, 0);
}

void server_view_set(const server_row_t *rows, int n, const char *note)
{
    for (int i = 0; i < SERVER_ROWS; i++) {
        if (i >= n) {
            lv_obj_add_flag(s_row[i].card, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        s_row[i].id = rows[i].id;
        lv_obj_remove_flag(s_row[i].card, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_row[i].name, rows[i].name);
        lv_label_set_text(s_row[i].state, rows[i].state);
        lv_label_set_text(s_row[i].place, ui_place_symbol(rows[i].place));
        lv_obj_set_style_text_color(s_row[i].state, lv_color_hex(rows[i].color), 0);
        if (rows[i].active) lv_obj_remove_flag(s_row[i].check, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_row[i].check, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(s_note, note);
    lv_obj_align(s_note, LV_ALIGN_TOP_MID, 0, 66 + (n < SERVER_ROWS ? n : SERVER_ROWS) * 88 + 2);
}
