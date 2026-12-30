#include "history_view.h"

#include "box_lang.h"

#define ROW 100

static lv_obj_t *s_list, *s_box, *s_button, *s_word, *s_second, *s_says;
static ui_look_t s_look;
static void (*s_open)(int row), (*s_tapped)(void), (*s_tapped2)(void), (*s_read)(int turn);

static void row_cb(lv_event_t *e) { s_open((int)(intptr_t)lv_event_get_user_data(e)); }
static void button_cb(lv_event_t *e) { s_tapped(); }
static void second_cb(lv_event_t *e) { s_tapped2(); }

static void read_cb(lv_event_t *e) { s_read((int)(intptr_t)lv_event_get_user_data(e)); }

static lv_obj_t *text(lv_obj_t *parent, int size, uint32_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, ui_font(size), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    return l;
}

static lv_obj_t *scrolling(lv_obj_t *screen, const char *title, int h)
{
    ui_set_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = text(screen, 28, UI_FG, title);
    lv_obj_set_pos(t, 26, 20);
    lv_obj_set_size(t, 428, lv_font_get_line_height(ui_font(28)));
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_t *o = lv_obj_create(screen);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, 66);
    lv_obj_set_size(o, 480, h);
    lv_obj_set_scroll_dir(o, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_bottom(o, 24, 0);
    return o;
}

static void middle(lv_obj_t *parent, const char *note, int y, int size)
{
    lv_obj_t *l = text(parent, size, UI_DIM, note);
    lv_obj_set_width(l, 420);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
}

void history_list_create(lv_obj_t *screen, const char *title, ui_look_t look, void (*open)(int row))
{
    s_open = open;
    s_look = look;
    s_list = scrolling(screen, title, 414);
}

void history_list_set(const history_row_t *rows, int n, const char *note)
{
    const int32_t at = lv_obj_get_scroll_y(s_list);
    lv_obj_clean(s_list);
    for (int i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_create(s_list);
        lv_obj_set_pos(c, 24, i * ROW);
        lv_obj_set_size(c, 432, ROW - 10);
        ui_card(c, 22);
        lv_obj_set_style_bg_color(c, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(c, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        const char *symbol = rows[i].on ? LV_SYMBOL_OK : s_look == UI_DICTATION ? LV_SYMBOL_EDIT : "\xEF\x82\x86" /* two speech bubbles */;
        lv_obj_align(ui_icon_create(c, symbol, i, 48), LV_ALIGN_LEFT_MID, 14, 0);
        lv_obj_t *t = text(c, 20, UI_FG, rows[i].text);
        lv_obj_set_size(t, 342, 2 * lv_font_get_line_height(ui_font(20)));
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(t, 76, 9);
        lv_obj_t *d = text(c, 16, rows[i].on ? UI_OK : UI_DIM, rows[i].detail);
        lv_obj_set_size(d, 342, lv_font_get_line_height(ui_font(16)));
        lv_label_set_long_mode(d, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(d, 76, 62);
    }
    middle(s_list, note, n ? n * ROW + 6 : 130, n ? 16 : 20);
    lv_obj_scroll_to_y(s_list, at, LV_ANIM_OFF);
}

static lv_obj_t *below(lv_obj_t *screen, int x, int w, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(screen);
    lv_obj_set_pos(b, x, 396);
    lv_obj_set_size(b, w, 64);
    ui_card(b, 32);
    lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);   // until there is something to do it with
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static void buttons(bool shown)
{
    if (s_says) lv_obj_delete(s_says);
    s_says = NULL;
    lv_obj_t *all[] = {s_button, s_second};
    for (int i = 0; i < 2; i++) {
        if (!all[i]) continue;
        if (shown) lv_obj_remove_flag(all[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(all[i], LV_OBJ_FLAG_HIDDEN);
    }
}

void history_page_second(const char *word, void (*tapped)(void))
{
    s_tapped2 = tapped;
    s_second = below(lv_obj_get_parent(s_button), 24, 210, second_cb);
    lv_obj_set_pos(s_button, 246, 396);
    lv_obj_set_width(s_button, 210);
    lv_obj_t *l = text(s_second, 24, UI_FG, "");
    lv_label_set_text_fmt(l, LV_SYMBOL_EDIT "  %s", word);
    lv_obj_center(l);
    lv_obj_center(s_word);
}

void history_page_says(const char *what)
{
    buttons(!what);
    if (!what) return;
    s_says = text(lv_obj_get_parent(s_button), 20, UI_DIM, what);
    lv_obj_set_width(s_says, 432);
    lv_obj_set_style_text_align(s_says, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_says, LV_ALIGN_TOP_MID, 0, 416);
}

void history_page_create(lv_obj_t *screen, const char *when, ui_look_t look, const char *button, void (*tapped)(void))
{
    s_look = look;
    s_tapped = tapped;
    s_box = scrolling(screen, when, 320);
    lv_obj_set_flex_flow(s_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_box, 8, 0);
    lv_obj_set_style_pad_hor(s_box, 26, 0);
    s_second = s_says = NULL;
    s_button = below(screen, 24, 432, button_cb);
    s_word = text(s_button, 24, UI_INK, "");
    history_page_button(button, false);
}

static lv_obj_t *paragraph(lv_obj_t *parent, uint32_t color, const char *s)
{
    lv_obj_t *l = text(parent, 20, color, s);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

#define PLAY 52

static void question(const hp_turn_t *t, int i)
{
    if (!t->job[0]) {
        paragraph(s_box, UI_DIM, t->question);
        return;
    }
    lv_obj_t *row = lv_obj_create(s_box);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(row, PLAY, 0);
    lv_obj_set_width(paragraph(row, UI_DIM, t->question), 428 - PLAY - 12);
    lv_obj_t *b = lv_obj_create(row);
    ui_card(b, PLAY / 2);
    lv_obj_set_size(b, PLAY, PLAY);
    lv_obj_align(b, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_set_style_bg_color(b, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, read_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_center(text(b, 20, s_look == UI_KIDS ? ui_look_color(UI_KIDS) : UI_ACCENT, LV_SYMBOL_PLAY));
}

void history_page_turns(const hp_turn_t *turns, int n, void (*read)(int turn))
{
    s_read = read;
    lv_obj_clean(s_box);
    for (int i = 0; i < n; i++) {
        question(&turns[i], i);
        paragraph(s_box, UI_FG, turns[i].answer);
        lv_obj_t *gap = lv_obj_create(s_box);
        lv_obj_remove_style_all(gap);
        lv_obj_set_size(gap, 1, 6);
    }
    buttons(true);
    lv_obj_update_layout(s_box);
    lv_obj_scroll_to_y(s_box, LV_COORD_MAX, LV_ANIM_OFF);
}

void history_page_text(const char *t)
{
    lv_obj_clean(s_box);
    paragraph(s_box, UI_FG, t);
    buttons(true);
}

void history_page_note(const char *note)
{
    lv_obj_clean(s_box);
    lv_obj_t *l = text(s_box, 20, UI_DIM, note);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(l, 130, 0);
    buttons(false);
}

void history_page_button(const char *word, bool sure)
{
    const bool talks = s_look != UI_DICTATION;   // it goes on by talking: the colour of the button for that
    if (talks) ui_accent_look(s_button, s_look);
    else lv_obj_set_style_bg_color(s_button, lv_color_hex(sure ? UI_BAD : UI_CARD), 0);
    lv_obj_set_style_text_color(s_word, lv_color_hex(talks ? UI_INK : sure ? UI_BG : UI_FG), 0);
    if (talks) lv_label_set_text_fmt(s_word, "%s  %s", ui_look_symbol(s_look), word);
    else lv_label_set_text_fmt(s_word, LV_SYMBOL_TRASH "  %s", word);
    lv_obj_center(s_word);
}
