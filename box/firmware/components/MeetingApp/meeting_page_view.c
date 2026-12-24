#include "meeting_page_view.h"

#include "box_lang.h"
#include "box_ui.h"

#define SYM_MIC "\xEF\x84\xB0"   // U+F130, it is in ui_font_*

static lv_obj_t *s_top, *s_title, *s_when, *s_state, *s_button, *s_note;
static void (*s_talk)(void);

static void talk_cb(lv_event_t *e) { s_talk(); }

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_width(l, 424);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

void meeting_page_view_create(lv_obj_t *screen, void (*talk)(void))
{
    s_talk = talk;
    ui_set_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    s_top = lv_obj_create(screen);   // one below the other: a title has one to three lines
    lv_obj_remove_style_all(s_top);
    lv_obj_set_size(s_top, 480, 230);
    lv_obj_set_flex_flow(s_top, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_top, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_top, 10, 0);
    lv_obj_remove_flag(s_top, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_top, LV_ALIGN_TOP_MID, 0, 26);
    s_title = text(s_top, ui_font(28), UI_FG);
    s_when = text(s_top, ui_font(20), UI_DIM);
    s_state = text(s_top, ui_font(20), UI_DIM);

    s_button = lv_obj_create(screen);
    lv_obj_set_size(s_button, 330, 84);
    lv_obj_align(s_button, LV_ALIGN_TOP_MID, 0, 272);
    ui_card(s_button, 42);
    lv_obj_remove_flag(s_button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_button, talk_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_flex_flow(s_button, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_button, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_button, 14, 0);
    lv_obj_t *mic = text(s_button, ui_font(28), UI_ACCENT), *word = text(s_button, ui_font(24), UI_FG);
    lv_obj_set_width(mic, LV_SIZE_CONTENT);
    lv_obj_set_width(word, LV_SIZE_CONTENT);
    lv_label_set_text(mic, SYM_MIC);
    lv_label_set_text(word, tr("Talk about it"));

    s_note = text(screen, ui_font(16), UI_DIM);
    lv_obj_set_width(s_note, 400);
}

void meeting_page_view_set(const meeting_page_t *p)
{
    lv_label_set_text(s_title, p->title);
    lv_label_set_text(s_when, p->when);
    lv_label_set_text(s_state, p->state);
    lv_obj_set_style_text_color(s_state, lv_color_hex(p->color), 0);
    lv_label_set_text(s_note, p->note);
    if (p->talk) lv_obj_remove_flag(s_button, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_button, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(s_note, LV_ALIGN_TOP_MID, 0, p->talk ? 374 : 290);
}
