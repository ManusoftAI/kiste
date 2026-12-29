#include "modes_view.h"

#include <stdio.h>
#include <string.h>

#include "box_lang.h"

#define TABS 3
#define TAB_H 42
#define ROW 60
#define ABOVE 20   // a finger is wider than the switch, and in the header there is nothing to tap

static lv_obj_t *s_tab[TABS], *s_word[TABS], *s_more, *s_choice, *s_card;
static struct { lv_obj_t *row, *dot, *symbol, *name; } s_row[MODES_ROWS];
static char s_says[MODES_ROWS][40];   // as in the rows, whose labels shorten it
static int s_rows, s_high;            // s_high: room for the choice
static ui_look_t s_now;
static void (*s_pick)(ui_look_t look);
static struct { char name[MODES_ROWS][40]; int n, at; void (*pick)(int i); } s_goals;
static const ui_look_t KINDS[] = {UI_ASK, UI_KIDS};

static const char *name_of(ui_look_t look)
{
    switch (look) {
    case UI_DICTATION: return tr("Dictate");
    case UI_MEETING: return tr("Meeting");
    case UI_KIDS: return tr("Kids");
    default: return tr("Ask");
    }
}

static bool asks(ui_look_t look) { return look == UI_ASK || look == UI_KIDS; }

ui_look_t modes_beside(ui_look_t now, int step, bool meeting)
{
    const int to = (asks(now) ? 0 : (int)now) + step;
    return to < 0 || to >= (meeting ? TABS : TABS - 1) ? now : (ui_look_t)to;
}

bool modes_choosing(void) { return s_choice && !lv_obj_has_flag(s_choice, LV_OBJ_FLAG_HIDDEN); }

void modes_choose(bool open)
{
    if (open && s_rows > 1) lv_obj_remove_flag(s_choice, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_choice, LV_OBJ_FLAG_HIDDEN);
}

static void tab_cb(lv_event_t *e)
{
    const ui_look_t look = (ui_look_t)(intptr_t)lv_event_get_user_data(e);
    if (s_rows > 1 && (look == UI_ASK ? asks(s_now) : look == s_now)) modes_choose(true);
    else s_pick(look);
}

// The tab shows what its zone feels
static void zone_cb(lv_event_t *e)
{
    lv_obj_t *tab = lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) lv_obj_add_state(tab, LV_STATE_PRESSED);
    else lv_obj_remove_state(tab, LV_STATE_PRESSED);
}

static void row_cb(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    modes_choose(false);
    if (asks(s_now)) s_pick(KINDS[i]);
    else if (i < s_goals.n) s_goals.pick(i);
}

static void away_cb(lv_event_t *e) { modes_choose(false); }

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, ui_look_t look)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(o, lv_color_hex(UI_OFF), 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, (void *)(intptr_t)look);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, ui_font(20), 0);
    lv_label_set_text(l, s);
    return l;
}

void modes_create(lv_obj_t *parent, int y, int bottom, bool meeting, void (*pick)(ui_look_t look))
{
    s_pick = pick;
    const int n = meeting ? TABS : TABS - 1, w = (432 - 6) / n;
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_set_pos(bar, 24, y);
    lv_obj_set_size(bar, 432, TAB_H + 6);
    ui_card(bar, TAB_H / 2 + 3);
    s_tab[TABS - 1] = NULL;
    for (int i = 0; i < n; i++) {
        s_tab[i] = box(bar, 3 + i * w, 3, w, TAB_H, tab_cb, (ui_look_t)i);
        lv_obj_remove_flag(s_tab[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(s_tab[i], ui_radius(TAB_H / 2), 0);
        s_word[i] = text(s_tab[i], "");
        // Not lv_obj_set_ext_click_area: it ends at the edge of the bar. The outer ones go on to the edge of the display
        const int from = i ? 27 + i * w : 0, to = i < n - 1 ? 27 + (i + 1) * w : 480;
        lv_obj_t *zone = lv_obj_create(parent);
        lv_obj_remove_style_all(zone);
        lv_obj_set_pos(zone, from, y - ABOVE);
        lv_obj_set_size(zone, to - from, bottom - y + ABOVE);
        lv_obj_remove_flag(zone, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(zone, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(zone, zone_cb, LV_EVENT_PRESSED, s_tab[i]);
        lv_obj_add_event_cb(zone, zone_cb, LV_EVENT_RELEASED, s_tab[i]);
        lv_obj_add_event_cb(zone, zone_cb, LV_EVENT_PRESS_LOST, s_tab[i]);
    }
    s_more = lv_label_create(bar);
    lv_obj_set_style_text_font(s_more, ui_font(16), 0);
    lv_obj_set_style_text_color(s_more, lv_color_hex(UI_DIM), 0);
    lv_label_set_text(s_more, LV_SYMBOL_DOWN);

    // What is behind the chosen one, over everything else: a tap beside it closes it again
    s_choice = lv_obj_create(parent);
    lv_obj_remove_style_all(s_choice);
    lv_obj_set_size(s_choice, 480, 480);
    lv_obj_remove_flag(s_choice, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_choice, away_cb, LV_EVENT_CLICKED, NULL);
    s_card = lv_obj_create(s_choice);
    lv_obj_set_y(s_card, y + TAB_H + 12);
    s_high = 480 - 8 - (y + TAB_H + 12);
    ui_card(s_card, 24);
    if (!ui_theme()->border) {   // it lies on other cards
        lv_obj_set_style_outline_width(s_card, 1, 0);
        lv_obj_set_style_outline_color(s_card, lv_color_hex(UI_OFF), 0);
    }
    for (int i = 0; i < MODES_ROWS; i++) {
        lv_obj_t *row = s_row[i].row = box(s_card, 6, 6, 0, ROW, row_cb, (ui_look_t)i);
        lv_obj_set_style_radius(row, ui_radius(18), 0);
        lv_obj_t *dot = s_row[i].dot = lv_obj_create(row);
        lv_obj_remove_style_all(dot);
        lv_obj_remove_flag(dot, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
        lv_obj_set_style_radius(dot, ui_radius(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        s_row[i].symbol = text(dot, "");
        lv_obj_set_style_text_color(s_row[i].symbol, lv_color_hex(UI_INK), 0);
        s_row[i].name = text(row, "");
        lv_label_set_long_mode(s_row[i].name, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_color(s_row[i].name, lv_color_hex(UI_FG), 0);
        s_says[i][0] = 0;
    }
    s_goals.n = 0;   // of the design before
    modes_choose(false);
    modes_set(UI_ASK);
}

// The rows and the arrow, for the chosen one of the switch
static void behind(void)
{
    const bool ask = asks(s_now), goals = s_now == UI_DICTATION && s_goals.n > 1;
    s_rows = ask ? 2 : goals ? s_goals.n : 0;
    if (!s_rows) modes_choose(false);
    const int w = ask ? 236 : 276, at = ask ? s_now == UI_KIDS : s_goals.at;
    const int h = s_rows * ROW + 12 > s_high ? (s_high - 12) / s_rows : ROW, dot = LV_MIN(38, h - 6);
    const int tab = 24 + 3 + (ask ? 0 : lv_obj_get_style_width(s_tab[1], 0) * 3 / 2) - (ask ? 3 : w / 2);
    lv_obj_set_x(s_card, LV_CLAMP(24, tab, 456 - w));
    lv_obj_set_size(s_card, w, s_rows * h + 12);
    for (int i = 0; i < MODES_ROWS; i++) {
        if (i >= s_rows) {
            lv_obj_add_flag(s_row[i].row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const char *name = ask ? name_of(KINDS[i]) : s_goals.name[i];
        lv_obj_remove_flag(s_row[i].row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(s_row[i].row, 6, 6 + i * h);
        lv_obj_set_size(s_row[i].row, w - 12, h);
        lv_obj_set_style_bg_opa(s_row[i].row, i == at ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_size(s_row[i].dot, dot, dot);
        lv_obj_align(s_row[i].dot, LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_set_style_bg_color(s_row[i].dot, lv_color_hex(ui_look_color(ask ? KINDS[i] : UI_DICTATION)), 0);
        lv_label_set_text_static(s_row[i].symbol, ask ? ui_look_symbol(KINDS[i]) : i ? LV_SYMBOL_KEYBOARD : ui_look_symbol(UI_DICTATION));
        lv_obj_center(s_row[i].symbol);
        lv_obj_set_size(s_row[i].name, w - 12 - 60 - 8, lv_font_get_line_height(ui_font(20)));
        lv_obj_align(s_row[i].name, LV_ALIGN_LEFT_MID, 60, 0);
        if (strcmp(s_says[i], name) != 0) {
            snprintf(s_says[i], sizeof(s_says[i]), "%s", name);
            lv_label_set_text(s_row[i].name, s_says[i]);
        }
    }
    const int on = ask ? 0 : 1;
    for (int i = 0; i < TABS && s_tab[i]; i++) lv_obj_align(s_word[i], LV_ALIGN_CENTER, s_rows && i == on ? -11 : 0, 0);
    if (s_rows) lv_obj_remove_flag(s_more, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_more, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align_to(s_more, s_word[on], LV_ALIGN_OUT_RIGHT_MID, 8, 1);
}

void modes_goals(const char *const *names, int n, int at, void (*pick)(int i))
{
    n = LV_MIN(n, MODES_ROWS);
    bool same = n == s_goals.n && at == s_goals.at;
    for (int i = 0; i < n && same; i++) same = strcmp(s_goals.name[i], names[i]) == 0;
    s_goals.pick = pick;
    if (same) return;
    s_goals.n = n;
    s_goals.at = at;
    for (int i = 0; i < n; i++) snprintf(s_goals.name[i], sizeof(s_goals.name[i]), "%s", names[i]);
    behind();
}

void modes_set(ui_look_t now)
{
    if ((now == UI_DICTATION) != (s_now == UI_DICTATION)) modes_choose(false);
    s_now = now;
    for (int i = 0; i < TABS && s_tab[i]; i++) {
        const bool on = i == 0 ? asks(now) : i == (int)now;
        lv_obj_set_style_bg_opa(s_tab[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(s_word[i], lv_color_hex(on ? UI_FG : UI_DIM), 0);
        lv_label_set_text(s_word[i], name_of(i == 0 && now == UI_KIDS ? UI_KIDS : (ui_look_t)i));
    }
    behind();
}
