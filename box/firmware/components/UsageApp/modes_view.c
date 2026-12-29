#include "modes_view.h"

#include "box_lang.h"

#define TABS 3
#define TAB_H 42
#define ROW 54
#define ABOVE 20   // a finger is wider than the switch, and in the header there is nothing to tap

static lv_obj_t *s_tab[TABS], *s_word[TABS], *s_more, *s_choice, *s_kind[2];
static ui_look_t s_now;
static void (*s_pick)(ui_look_t look);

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
    if (open) lv_obj_remove_flag(s_choice, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_choice, LV_OBJ_FLAG_HIDDEN);
}

static void tab_cb(lv_event_t *e)
{
    const ui_look_t look = (ui_look_t)(intptr_t)lv_event_get_user_data(e);
    if (look == UI_ASK && asks(s_now)) modes_choose(true);
    else s_pick(look);
}

// The tab shows what its zone feels
static void zone_cb(lv_event_t *e)
{
    lv_obj_t *tab = lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) lv_obj_add_state(tab, LV_STATE_PRESSED);
    else lv_obj_remove_state(tab, LV_STATE_PRESSED);
}

static void kind_cb(lv_event_t *e)
{
    modes_choose(false);
    s_pick((ui_look_t)(intptr_t)lv_event_get_user_data(e));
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
    s_more = lv_label_create(s_tab[0]);
    lv_obj_set_style_text_font(s_more, ui_font(16), 0);
    lv_obj_set_style_text_color(s_more, lv_color_hex(UI_DIM), 0);
    lv_label_set_text(s_more, LV_SYMBOL_DOWN);

    // The ways to ask, over everything else: a tap beside it closes it again
    s_choice = lv_obj_create(parent);
    lv_obj_remove_style_all(s_choice);
    lv_obj_set_size(s_choice, 480, 480);
    lv_obj_remove_flag(s_choice, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_choice, away_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *card = lv_obj_create(s_choice);
    lv_obj_set_pos(card, 24, y + TAB_H + 12);
    lv_obj_set_size(card, 236, 2 * ROW + 12);
    ui_card(card, 24);
    if (!ui_theme()->border) {   // it lies on other cards
        lv_obj_set_style_outline_width(card, 1, 0);
        lv_obj_set_style_outline_color(card, lv_color_hex(UI_OFF), 0);
    }
    static const ui_look_t kinds[] = {UI_ASK, UI_KIDS};
    for (int i = 0; i < 2; i++) {
        s_kind[i] = box(card, 6, 6 + i * ROW, 224, ROW, kind_cb, kinds[i]);
        lv_obj_set_style_radius(s_kind[i], ui_radius(18), 0);
        lv_obj_t *dot = lv_obj_create(s_kind[i]);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 38, 38);
        lv_obj_remove_flag(dot, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
        lv_obj_set_style_radius(dot, ui_radius(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(ui_look_color(kinds[i])), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_t *l = text(dot, ui_look_symbol(kinds[i]));
        lv_obj_set_style_text_color(l, lv_color_hex(UI_INK), 0);
        lv_obj_center(l);
        l = text(s_kind[i], name_of(kinds[i]));
        lv_obj_set_style_text_color(l, lv_color_hex(UI_FG), 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 60, 0);
    }
    modes_choose(false);
    modes_set(UI_ASK);
}

void modes_set(ui_look_t now)
{
    s_now = now;
    for (int i = 0; i < TABS && s_tab[i]; i++) {
        const bool on = i == 0 ? asks(now) : i == (int)now;
        lv_obj_set_style_bg_opa(s_tab[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(s_word[i], lv_color_hex(on ? UI_FG : UI_DIM), 0);
        lv_label_set_text(s_word[i], name_of(i == 0 && now == UI_KIDS ? UI_KIDS : (ui_look_t)i));
        lv_obj_align(s_word[i], LV_ALIGN_CENTER, i == 0 && on ? -11 : 0, 0);
    }
    if (asks(now)) lv_obj_remove_flag(s_more, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_more, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align_to(s_more, s_word[0], LV_ALIGN_OUT_RIGHT_MID, 8, 1);
    for (int i = 0; i < 2; i++) lv_obj_set_style_bg_opa(s_kind[i], (i == 1) == (now == UI_KIDS) ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}
