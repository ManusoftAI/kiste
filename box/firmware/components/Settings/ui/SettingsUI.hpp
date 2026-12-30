#pragma once

#include <initializer_list>

#include "lvgl.h"
#include "box_config.h"
#include "box_lang.h"
#include "box_ui.h"

namespace esp_brookesia::apps::settings_ui {

static constexpr lv_coord_t PAGE_HORIZONTAL_MARGIN = 20;
static constexpr lv_coord_t CONTENT_TOP = 24;   // no headline and no back arrow: the left key goes back
static constexpr lv_coord_t CONTENT_BOTTOM_MARGIN = 24;
static constexpr lv_coord_t ROW_HEIGHT = 68;
static constexpr lv_coord_t CONTROL_PANEL_HEIGHT = 140;

inline lv_obj_t *create_page(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_hex(UI_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *page = lv_obj_create(screen);
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, lv_pct(100), lv_pct(100));
    lv_obj_center(page);
    ui_set_background(page);
    lv_obj_clear_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(page);   // callers measure the page; without this it is 0 wide and everything on it invisible
    return page;
}

struct Confirmation {
    lv_obj_t *root;
    lv_obj_t *feedback;
    lv_obj_t *cancel;
    lv_obj_t *confirm;

    bool visible() const
    {
        return root && !lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN);
    }
};

inline Confirmation create_confirmation(lv_obj_t *parent, const char *title, const char *body,
                                         const char *action, lv_event_cb_t callback, void *context)
{
    Confirmation dialog = {};
    dialog.root = create_page(parent);
    lv_obj_add_flag(dialog.root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *headline = lv_label_create(dialog.root);
    lv_label_set_text(headline, title);
    lv_obj_set_style_text_font(headline, ui_font(28), LV_PART_MAIN);
    lv_obj_set_style_text_color(headline, lv_color_hex(UI_FG), LV_PART_MAIN);
    lv_obj_set_pos(headline, 26, 20);

    constexpr lv_coord_t button_height = 64;
    const lv_coord_t width = lv_obj_get_content_width(dialog.root) - 2 * PAGE_HORIZONTAL_MARGIN;
    lv_obj_t *notice = lv_label_create(dialog.root);
    lv_obj_set_width(notice, width);
    lv_obj_set_style_text_font(notice, ui_font(20), LV_PART_MAIN);
    lv_obj_set_style_text_color(notice, lv_color_hex(UI_FG), LV_PART_MAIN);
    lv_obj_set_style_text_line_space(notice, 4, LV_PART_MAIN);
    lv_label_set_text(notice, body);
    lv_obj_align(notice, LV_ALIGN_TOP_MID, 0, 76);

    dialog.feedback = lv_label_create(dialog.root);
    lv_obj_set_width(dialog.feedback, width);
    lv_obj_set_style_text_font(dialog.feedback, ui_font(20), LV_PART_MAIN);
    lv_obj_set_style_text_color(dialog.feedback, lv_color_hex(UI_ACCENT), LV_PART_MAIN);
    lv_obj_align(dialog.feedback, LV_ALIGN_BOTTOM_MID, 0, -(CONTENT_BOTTOM_MARGIN + button_height + 16));

    auto add_button = [&](const char *text, bool confirm) {
        lv_obj_t *button = lv_button_create(dialog.root);
        lv_obj_set_style_bg_color(button, lv_color_hex(UI_CARD), LV_PART_MAIN);
        lv_obj_set_style_bg_color(button, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_set_style_shadow_width(button, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(button, ui_radius(22), LV_PART_MAIN);
        ui_line(button, LV_PART_MAIN);
        lv_obj_set_size(button, (width - 12) / 2, button_height);
        lv_obj_align(button, confirm ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_LEFT,
                     confirm ? -PAGE_HORIZONTAL_MARGIN : PAGE_HORIZONTAL_MARGIN, -CONTENT_BOTTOM_MARGIN);
        lv_obj_t *caption = lv_label_create(button);
        lv_obj_set_style_text_font(caption, ui_font(20), LV_PART_MAIN);
        lv_obj_set_style_text_color(caption, lv_color_hex(confirm ? UI_ACCENT : UI_FG), LV_PART_MAIN);
        lv_label_set_text(caption, text);
        lv_obj_center(caption);
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, context);
        return button;
    };
    dialog.cancel = add_button(tr("Cancel"), false);
    dialog.confirm = add_button(action, true);
    return dialog;
}

// Eight of them fit without scrolling
inline lv_obj_t *add_home_card(lv_obj_t *page, int index, const char *symbol,
                               const char *title, const char *summary, lv_obj_t **value)
{
    constexpr lv_coord_t gap = 12;
    const lv_coord_t width = (lv_obj_get_content_width(page) - 2 * PAGE_HORIZONTAL_MARGIN - gap) / 2;
    const lv_coord_t height = (lv_obj_get_content_height(page) - CONTENT_TOP - CONTENT_BOTTOM_MARGIN - 3 * gap) / 4;
    lv_obj_t *card = lv_button_create(page);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, width, height);
    lv_obj_set_pos(card, PAGE_HORIZONTAL_MARGIN + (index % 2) * (width + gap),
                   CONTENT_TOP + (index / 2) * (height + gap));
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_radius(card, ui_radius(22), LV_PART_MAIN);
    ui_line(card, LV_PART_MAIN);
    lv_obj_set_style_text_color(card, lv_color_hex(UI_FG), LV_PART_MAIN);

    lv_obj_align(ui_icon_create(card, symbol, index, 48), LV_ALIGN_LEFT_MID, 14, 0);

    auto add_text = [&](const char *text, int size, uint32_t color, lv_coord_t y) {
        lv_obj_t *label = lv_label_create(card);
        lv_obj_set_style_text_font(label, ui_font(size), LV_PART_MAIN);
        lv_obj_set_style_text_color(label, lv_color_hex(color), LV_PART_MAIN);
        lv_obj_set_size(label, width - 74 - 8, lv_font_get_line_height(ui_font(size)));
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(label, text);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 74, y);
        return label;
    };
    add_text(title, 20, UI_FG, -13);
    lv_obj_t *detail = add_text(summary, 16, UI_DIM, 14);
    if (value != nullptr) {
        *value = detail;
    }
    return card;
}

inline lv_obj_t *create_content_list(lv_obj_t *page)
{
    lv_obj_update_layout(page);
    const lv_coord_t content_width = lv_obj_get_content_width(page) - PAGE_HORIZONTAL_MARGIN * 2;
    const lv_coord_t content_height = lv_obj_get_content_height(page) - CONTENT_TOP - CONTENT_BOTTOM_MARGIN;
    lv_obj_t *list = lv_list_create(page);
    lv_obj_set_size(list, content_width, content_height);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, CONTENT_TOP);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
    return list;
}

inline void init_list_styles(
    lv_style_t &list, lv_style_t &row, lv_style_t &section, lv_style_t &pressed)
{
    lv_style_init(&list);
    lv_style_set_pad_all(&list, 0);
    lv_style_set_pad_row(&list, 6);
    lv_style_set_border_width(&list, 0);
    lv_style_set_radius(&list, 0);
    lv_style_set_bg_color(&list, lv_color_hex(UI_BG));
    lv_style_set_bg_opa(&list, LV_OPA_TRANSP);

    lv_style_init(&row);
    lv_style_set_height(&row, ROW_HEIGHT);
    lv_style_set_pad_hor(&row, 18);
    lv_style_set_pad_ver(&row, 12);
    lv_style_set_pad_column(&row, 14);
    lv_style_set_border_width(&row, 0);
    lv_style_set_radius(&row, ui_radius(22));
    lv_style_set_outline_width(&row, ui_theme()->border);   // see ui_line()
    lv_style_set_outline_pad(&row, -ui_theme()->border);
    lv_style_set_outline_color(&row, lv_color_hex(ui_theme()->line));
    lv_style_set_bg_color(&row, lv_color_hex(UI_CARD));
    lv_style_set_bg_opa(&row, LV_OPA_COVER);
    lv_style_set_text_font(&row, ui_font(20));
    lv_style_set_text_color(&row, lv_color_hex(UI_FG));

    lv_style_init(&section);
    lv_style_set_text_font(&section, ui_font(20));
    lv_style_set_text_color(&section, lv_color_hex(UI_DIM));
    lv_style_set_bg_color(&section, lv_color_hex(UI_BG));
    lv_style_set_bg_opa(&section, LV_OPA_TRANSP);
    lv_style_set_pad_left(&section, 4);
    lv_style_set_pad_right(&section, 4);
    lv_style_set_pad_top(&section, 8);
    lv_style_set_pad_bottom(&section, 4);

    lv_style_init(&pressed);
    lv_style_set_bg_color(&pressed, lv_color_hex(UI_PRESSED));
    lv_style_set_bg_opa(&pressed, LV_OPA_COVER);
    lv_style_set_text_color(&pressed, lv_color_hex(UI_FG));
}

inline void reset_list_styles(
    lv_style_t &list, lv_style_t &row, lv_style_t &section, lv_style_t &pressed)
{
    lv_style_reset(&list);
    lv_style_reset(&row);
    lv_style_reset(&section);
    lv_style_reset(&pressed);
}

inline lv_obj_t *add_section(lv_obj_t *list, const char *text, lv_style_t &section_style)
{
    lv_obj_t *section = lv_list_add_text(list, text);
    lv_obj_add_style(section, &section_style, LV_PART_MAIN);
    return section;
}

inline lv_obj_t *get_button_label(lv_obj_t *button)
{
    const uint32_t child_count = lv_obj_get_child_count(button);
    for (uint32_t i = 0; i < child_count; ++i) {
        lv_obj_t *child = lv_obj_get_child(button, i);
        if (lv_obj_has_class(child, &lv_label_class)) {
            return child;
        }
    }
    return nullptr;
}

inline void use_ellipsis_for_button_label(lv_obj_t *button)
{
    lv_obj_set_flex_align(button, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *label = get_button_label(button);
    if (label != nullptr) {
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_flex_grow(label, 1);
    }
}

inline lv_obj_t *add_info_row(
    lv_obj_t *list, const char *symbol, const char *name, const char *value, lv_style_t &row_style)
{
    lv_obj_t *row = lv_list_add_button(list, symbol, nullptr);
    lv_obj_add_style(row, &row_style, LV_PART_MAIN);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    if (symbol != nullptr) {
        lv_obj_set_style_text_color(lv_obj_get_child(row, 0), lv_color_hex(UI_ACCENT), LV_PART_MAIN);
    }

    lv_obj_t *name_label = lv_label_create(row);
    lv_label_set_text(name_label, name);
    lv_label_set_long_mode(name_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_flex_grow(name_label, 1);
    lv_obj_set_style_text_font(name_label, ui_font(20), LV_PART_MAIN);
    lv_obj_set_style_text_color(name_label, lv_color_hex(UI_FG), LV_PART_MAIN);

    lv_obj_t *value_label = lv_label_create(row);
    lv_label_set_text(value_label, value);
    lv_label_set_long_mode(value_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(value_label, lv_pct(52));
    lv_obj_set_style_text_align(value_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_set_style_text_font(value_label, ui_font(20), LV_PART_MAIN);
    lv_obj_set_style_text_color(value_label, lv_color_hex(UI_DIM), LV_PART_MAIN);
    return row;
}

// Volume, brightness: `apply` with every movement, remembered when the finger is lifted (the flash does not like it more often)
inline lv_obj_t *add_level(lv_obj_t *list, const char *name, int which, int least, void (*apply)(int), lv_style_t &row_style)
{
    lv_obj_t *panel = lv_obj_create(list);
    lv_obj_add_style(panel, &row_style, LV_PART_MAIN);
    lv_obj_set_size(panel, lv_pct(100), CONTROL_PANEL_HEIGHT);
    lv_obj_set_style_pad_all(panel, 20, LV_PART_MAIN);
    lv_obj_remove_flag(panel, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, name);
    lv_obj_set_style_text_font(title, ui_font(24), LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_FG), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *percent = lv_label_create(panel);
    lv_label_set_text_fmt(percent, "%d%%", cfg_level(which));
    lv_obj_set_style_text_font(percent, ui_font(20), LV_PART_MAIN);
    lv_obj_set_style_text_color(percent, lv_color_hex(UI_ACCENT), LV_PART_MAIN);
    lv_obj_align(percent, LV_ALIGN_TOP_RIGHT, 0, 1);

    lv_obj_t *slider = lv_slider_create(panel);
    lv_obj_set_width(slider, lv_pct(100));
    lv_obj_set_height(slider, 16);
    lv_obj_set_ext_click_area(slider, 16);
    lv_obj_align(slider, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_slider_set_range(slider, least, 100);
    lv_slider_set_value(slider, cfg_level(which), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, lv_color_hex(UI_OFF), LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(UI_FG), LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 7, LV_PART_KNOB);
    for (int part : {LV_PART_MAIN, LV_PART_INDICATOR, LV_PART_KNOB}) {
        lv_obj_set_style_radius(slider, ui_radius(LV_RADIUS_CIRCLE), part);
    }
    lv_obj_add_event_cb(slider, [](lv_event_t *e) {
        lv_obj_t *s = lv_event_get_target_obj(e);
        const int value = lv_slider_get_value(s);
        lv_label_set_text_fmt(lv_obj_get_sibling(s, -1), "%d%%", value);
        lv_obj_add_flag(s, LV_OBJ_FLAG_USER_1);   // not remembered yet
        reinterpret_cast<void (*)(int)>(lv_event_get_user_data(e))(value);
    }, LV_EVENT_VALUE_CHANGED, reinterpret_cast<void *>(apply));
    // DELETE: the left key closes the page while the finger is still on it
    for (lv_event_code_t end : {LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST, LV_EVENT_DELETE}) {
        lv_obj_add_event_cb(slider, [](lv_event_t *e) {
            lv_obj_t *s = lv_event_get_target_obj(e);
            if (!lv_obj_has_flag(s, LV_OBJ_FLAG_USER_1)) return;
            lv_obj_remove_flag(s, LV_OBJ_FLAG_USER_1);
            cfg_level_set(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))), lv_slider_get_value(s));
        }, end, reinterpret_cast<void *>(static_cast<intptr_t>(which)));
    }
    return slider;
}

// The whole row is the switch: LV_EVENT_VALUE_CHANGED comes from the returned switch, also after a tap beside it
inline lv_obj_t *add_switch_row(lv_obj_t *list, const char *name, bool on, lv_style_t &row_style, lv_style_t &pressed_style)
{
    lv_obj_t *row = lv_list_add_button(list, nullptr, name);
    lv_obj_add_style(row, &row_style, LV_PART_MAIN);
    lv_obj_add_style(row, &pressed_style, LV_STATE_PRESSED);
    use_ellipsis_for_button_label(row);
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, 64, 36);
    lv_obj_set_ext_click_area(sw, 6);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_OFF), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_OK),
                              static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
    lv_obj_set_state(sw, LV_STATE_CHECKED, on);
    lv_obj_add_event_cb(row, [](lv_event_t *e) {
        if (lv_event_get_target_obj(e) != lv_event_get_current_target_obj(e)) return;   // the switch itself was tapped
        auto *s = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
        lv_obj_set_state(s, LV_STATE_CHECKED, !lv_obj_has_state(s, LV_STATE_CHECKED));
        lv_obj_send_event(s, LV_EVENT_VALUE_CHANGED, nullptr);
    }, LV_EVENT_CLICKED, sw);
    return sw;
}

inline lv_obj_t *add_note(lv_obj_t *list, const char *text, lv_style_t &section_style)
{
    lv_obj_t *note = add_section(list, text, section_style);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    return note;
}

// A design in its own colours, with a tick if it is in use
inline lv_obj_t *add_design_row(lv_obj_t *list, const ui_theme_t *design, bool in_use, lv_style_t &row_style, lv_style_t &pressed_style)
{
    lv_obj_t *row = lv_list_add_button(list, nullptr, nullptr);
    lv_obj_add_style(row, &row_style, LV_PART_MAIN);
    lv_obj_add_style(row, &pressed_style, LV_STATE_PRESSED);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *name = lv_label_create(row);
    lv_label_set_text(name, tr(design->name));
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_flex_grow(name, 1);
    if (in_use) {
        lv_obj_t *tick = lv_label_create(row);
        lv_label_set_text(tick, LV_SYMBOL_OK);
        lv_obj_set_style_text_color(tick, lv_color_hex(UI_ACCENT), LV_PART_MAIN);
    }
    lv_obj_t *colors = lv_obj_create(row);
    lv_obj_remove_style_all(colors);
    lv_obj_set_size(colors, 5 * 18, 26);
    lv_obj_remove_flag(colors, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    for (int i = 0; i < 5; i++) {
        lv_obj_t *c = lv_obj_create(colors);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, 18, 26);
        lv_obj_set_pos(c, i * 18, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(c, lv_color_hex(i == 4 ? design->bg : design->palette[i]), LV_PART_MAIN);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    }
    return row;
}

} // namespace esp_brookesia::apps::settings_ui
