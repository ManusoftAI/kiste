#include "SetupPage.hpp"
#include "box_lang.h"
#include "SettingsUI.hpp"
#include "../Settings.hpp"
#include "box_setup.h"
#include <cstdio>
#include <cstring>

namespace esp_brookesia::apps {

SetupPage &SetupPage::instance()
{
    static SetupPage page;
    return page;
}

void SetupPage::run()
{
    lv_obj_clean(lv_screen_active());
    _root = settings_ui::create_page(lv_screen_active());
    _shown[0] = 0;
    _own_wifi = true;

    // From the bottom up: button, three lines of text, and the code gets the rest.
    const int32_t top = settings_ui::CONTENT_TOP, button_h = 48;
    const int32_t button_top = lv_obj_get_content_height(_root) - settings_ui::CONTENT_BOTTOM_MARGIN - button_h;
    const int32_t text_top = button_top - 8 - 3 * lv_font_get_line_height(ui_font(20));
    _qr = lv_qrcode_create(_root);
    lv_qrcode_set_size(_qr, LV_CLAMP(132, text_top - 6 - top - 16, 260));   // 16: the border
    lv_qrcode_set_dark_color(_qr, lv_color_black());
    lv_qrcode_set_light_color(_qr, lv_color_white());
    lv_obj_set_style_border_width(_qr, 8, 0);   // quiet zone
    lv_obj_set_style_border_color(_qr, lv_color_white(), 0);
    lv_obj_align(_qr, LV_ALIGN_TOP_MID, 0, top);
    lv_obj_add_flag(_qr, LV_OBJ_FLAG_HIDDEN);

    _text = lv_label_create(_root);
    lv_obj_set_width(_text, 440);
    lv_obj_set_style_text_font(_text, ui_font(20), 0);
    lv_obj_set_style_text_color(_text, lv_color_hex(UI_FG), 0);
    lv_obj_set_style_text_align(_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(_text, 0, 0);
    lv_obj_align(_text, LV_ALIGN_TOP_MID, 0, text_top);

    _switch = lv_button_create(_root);
    lv_obj_set_size(_switch, 320, button_h);
    lv_obj_align(_switch, LV_ALIGN_BOTTOM_MID, 0, -settings_ui::CONTENT_BOTTOM_MARGIN);
    lv_obj_set_style_bg_color(_switch, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_color(_switch, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(_switch, 0, 0);
    lv_obj_set_style_radius(_switch, ui_radius(14), 0);
    ui_line(_switch, 0);
    _switch_text = lv_label_create(_switch);
    lv_obj_set_style_text_font(_switch_text, ui_font(20), 0);
    lv_obj_center(_switch_text);
    lv_obj_add_event_cb(_switch, [](lv_event_t *e) {
        auto *self = static_cast<SetupPage *>(lv_event_get_user_data(e));
        self->_own_wifi = !self->_own_wifi;
        if (box_setup_active()) box_setup_start(self->_own_wifi);
        else self->_start = true;
        self->refresh();
    }, LV_EVENT_CLICKED, this);

    _start = true;
    _timer = lv_timer_create([](lv_timer_t *t) { static_cast<SetupPage *>(lv_timer_get_user_data(t))->refresh(); }, 300, this);
    refresh();
}

void SetupPage::refresh()
{
    if (_start && !box_setup_active()) {
        _start = !box_setup_start(_own_wifi);
    }
    setup_info_t i;
    box_setup_get(&i);
    if (_start) i = {.mode = SETUP_STARTING};
    char qr[128] = "", text[256];
    switch (i.mode) {
    case SETUP_AP:
        if (i.joined) {
            snprintf(qr, sizeof(qr), "http://192.168.4.1/setup#c=%s", i.code);
            snprintf(text, sizeof(text), tr("Connected. The page opens by itself,\notherwise scan this code or open\nhttp://192.168.4.1/setup"));
        } else {
            snprintf(qr, sizeof(qr), "WIFI:T:WPA;S:%s;P:%s;;", i.ssid, i.pwd);
            snprintf(text, sizeof(text), tr("Scan with the camera of your phone, or\nWi-Fi: %s\nPassword: %s"), i.ssid, i.pwd);
        }
        break;
    case SETUP_LAN:
        snprintf(qr, sizeof(qr), "http://%s/setup#c=%s", i.ip, i.code);
        snprintf(text, sizeof(text), tr("Scan in the same Wi-Fi, or in a browser\nhttp://%s/setup\nCode: %s"), i.ip, i.code);
        break;
    case SETUP_STARTING:
        snprintf(text, sizeof(text), tr("\nLooking for networks ..."));
        break;
    case SETUP_FAILED:
        snprintf(text, sizeof(text), _own_wifi ? tr("\nIts own Wi-Fi does not start.") : tr("\nThe Kiste is not in a Wi-Fi right now."));
        break;
    case SETUP_DONE:
        snprintf(text, sizeof(text), tr("\nSaved."));
        break;
    default:
        snprintf(text, sizeof(text), tr("\nSetup closed."));
        break;
    }
    if (strcmp(qr, _shown) != 0) {
        strcpy(_shown, qr);
        if (qr[0]) {
            lv_qrcode_update(_qr, qr, strlen(qr));
            lv_obj_remove_flag(_qr, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(_qr, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (strcmp(lv_label_get_text(_text), text) != 0) lv_label_set_text(_text, text);
    const char *other = i.mode == SETUP_OFF ? tr("Open again") : _own_wifi ? tr("Open in the current Wi-Fi") : tr("Own Wi-Fi of the Kiste");
    if (i.mode == SETUP_OFF) _own_wifi = false;   // the button opens the own Wi-Fi again
    if (strcmp(lv_label_get_text(_switch_text), other) != 0) lv_label_set_text(_switch_text, other);
    if (i.mode == SETUP_DONE || i.mode == SETUP_STARTING) lv_obj_add_flag(_switch, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(_switch, LV_OBJ_FLAG_HIDDEN);
}

void SetupPage::close()
{
    box_setup_stop();
    if (_timer) lv_timer_delete(_timer);
    if (_root) lv_obj_delete(_root);
    _timer = nullptr;
    _root = _qr = _text = _switch = _switch_text = nullptr;
}

} // namespace esp_brookesia::apps
