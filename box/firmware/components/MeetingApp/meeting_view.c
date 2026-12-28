#include "meeting_view.h"

#include <stdio.h>
#include <string.h>
#include "box_lang.h"
#include "box_ui.h"

#define RED 0xE5484D   // recording is red in every design
#define BUTTON 176
#define SHIFT_MS 5000  // the dark picture moves a bit, against burn-in

static lv_obj_t *s_title, *s_time, *s_level, *s_ring, *s_button, *s_symbol, *s_word, *s_note, *s_battery, *s_list;
static lv_obj_t *s_dark, *s_dark_group, *s_dark_time;
static void (*s_start)(void), (*s_stop)(void), (*s_open_list)(void);
static bool s_recording, s_working, s_held, s_sent, s_key_sent;
static uint32_t s_down, s_blink;

void meeting_time(char *out, size_t n, uint32_t s)
{
    if (s < 3600) snprintf(out, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    else snprintf(out, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, s);
    return l;
}

static void set_text(lv_obj_t *l, const char *s)   // drawing costs battery: only if it is another one
{
    if (strcmp(lv_label_get_text(l), s) != 0) lv_label_set_text(l, s);
}

static void show(lv_obj_t *o, bool yes)
{
    if (yes == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (yes) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *round_shape(lv_obj_t *parent, int size, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, size, size);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void button_cb(lv_event_t *e)
{
    const lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        s_held = s_recording && !s_working;
        s_sent = false;
        s_down = lv_tick_get();
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        s_held = false;
    } else if (c == LV_EVENT_CLICKED && !s_recording && !s_working && !s_sent) {
        s_start();
    }
}

static void list_cb(lv_event_t *e) { if (!s_recording && !s_working) s_open_list(); }

void meeting_view_create(lv_obj_t *screen, void (*start)(void), void (*stop)(void), void (*list)(void))
{
    s_start = start;
    s_stop = stop;
    s_open_list = list;
    s_recording = s_working = s_held = s_sent = s_key_sent = false;
    ui_set_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    s_title = text(screen, ui_font(28), UI_FG, tr("Meeting"));
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 24);
    s_battery = text(screen, ui_font(16), UI_DIM, "");
    lv_obj_align(s_battery, LV_ALIGN_TOP_RIGHT, -26, 32);
    s_time = text(screen, ui_font(40), UI_FG, "");
    lv_obj_align(s_time, LV_ALIGN_TOP_MID, 0, 74);
    s_level = lv_bar_create(screen);
    lv_obj_set_size(s_level, 240, 8);
    lv_obj_align(s_level, LV_ALIGN_TOP_MID, 0, 134);
    lv_obj_set_style_bg_color(s_level, lv_color_hex(UI_OFF), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_level, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_level, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);

    s_button = round_shape(screen, BUTTON, RED);
    lv_obj_align(s_button, LV_ALIGN_CENTER, 0, 24);
    lv_obj_add_flag(s_button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_button, button_cb, LV_EVENT_ALL, NULL);
    s_symbol = round_shape(s_button, 56, 0xFFFFFF);
    lv_obj_remove_flag(s_symbol, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_symbol, LV_ALIGN_CENTER, 0, -18);
    s_word = text(s_button, ui_font(24), 0xFFFFFF, "");
    lv_obj_align(s_word, LV_ALIGN_CENTER, 0, 42);
    s_ring = lv_arc_create(screen);   // fills while the button is held
    lv_obj_set_size(s_ring, BUTTON + 36, BUTTON + 36);
    lv_obj_align(s_ring, LV_ALIGN_CENTER, 0, 24);
    lv_arc_set_rotation(s_ring, 270);
    lv_arc_set_bg_angles(s_ring, 0, 360);
    lv_arc_set_range(s_ring, 0, MEETING_HOLD_MS);
    lv_arc_set_value(s_ring, 0);
    lv_obj_remove_style(s_ring, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(s_ring, 10, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_ring, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_ring, lv_color_hex(UI_OFF), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_ring, lv_color_hex(RED), LV_PART_INDICATOR);

    s_note = text(screen, ui_font(20), UI_DIM, "");
    lv_obj_set_width(s_note, 432);
    lv_obj_align(s_note, LV_ALIGN_TOP_MID, 0, 388);

    s_list = lv_obj_create(screen);
    lv_obj_set_size(s_list, 240, 50);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, 418);
    ui_card(s_list, 25);
    lv_obj_remove_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_list, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(s_list, list_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(text(s_list, ui_font(20), UI_FG, tr("Recordings")));

    s_dark = lv_obj_create(screen);   // can be tapped: the first touch only wakes
    lv_obj_remove_style_all(s_dark);
    lv_obj_set_size(s_dark, 480, 480);
    lv_obj_set_style_bg_color(s_dark, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_dark, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_dark, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_dark, LV_OBJ_FLAG_HIDDEN);
    s_dark_group = lv_obj_create(s_dark);
    lv_obj_remove_style_all(s_dark_group);
    lv_obj_set_size(s_dark_group, 300, 60);
    lv_obj_remove_flag(s_dark_group, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_center(s_dark_group);
    lv_obj_t *dot = round_shape(s_dark_group, 26, RED);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(dot, LV_ALIGN_LEFT_MID, 40, 0);
    s_dark_time = text(s_dark_group, ui_font(40), 0xFFFFFF, "");
    lv_obj_align(s_dark_time, LV_ALIGN_LEFT_MID, 86, 0);
}

void meeting_view_set(const meeting_view_t *v)
{
    s_recording = v->recording;
    s_working = v->working;
    char s[32];
    meeting_time(s, sizeof(s), v->seconds);
    const bool dark = v->dark && v->recording;
    show(s_dark, dark);
    if (dark) {
        s_held = false;
        set_text(s_dark_time, s);
        const uint32_t step = lv_tick_get() / SHIFT_MS;
        if (step != s_blink) {
            s_blink = step;
            lv_obj_align(s_dark_group, LV_ALIGN_CENTER, (int)(step * 37 % 61) - 30, (int)(step * 53 % 121) - 60);
        }
        return;
    }
    show(s_time, v->recording || v->working || v->seconds);
    show(s_level, v->recording);
    show(s_ring, v->recording);
    const bool idle = !v->recording && !v->working;
    show(s_list, idle);
    lv_obj_set_y(s_note, idle ? 362 : 388);   // makes room for the button
    set_text(s_title, v->recording ? tr("Recording") : v->saved ? tr("Saved") : tr("Meeting"));
    set_text(s_time, s);
    if (lv_bar_get_value(s_level) != v->level) lv_bar_set_value(s_level, v->level, LV_ANIM_OFF);
    if (v->battery >= 0) {
        snprintf(s, sizeof(s), "%d%%", v->battery);
        set_text(s_battery, s);
    }
    set_text(s_word, v->working ? "…" : v->recording ? tr("Stop") : tr("Start"));
    lv_obj_set_style_radius(s_symbol, v->recording ? 8 : LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_opa(s_button, v->working ? LV_OPA_50 : LV_OPA_COVER, 0);
    int held = s_held ? (int)lv_tick_elaps(s_down) : 0;
    if (held >= MEETING_HOLD_MS) {
        s_held = false;
        s_sent = true;   // letting go now must not start the next one
        s_stop();
    }
    if (!v->key_ms) s_key_sent = false;
    if (v->recording && (int)v->key_ms > held) {
        held = (int)v->key_ms;
        if (held >= MEETING_HOLD_MS && !s_key_sent) {
            s_key_sent = true;
            s_stop();
        }
    }
    if (held > MEETING_HOLD_MS) held = MEETING_HOLD_MS;
    if (lv_arc_get_value(s_ring) != held) lv_arc_set_value(s_ring, held);
    set_text(s_note, v->note);
    lv_obj_set_style_text_color(s_note, lv_color_hex(v->bad ? UI_BAD : UI_DIM), 0);
}
