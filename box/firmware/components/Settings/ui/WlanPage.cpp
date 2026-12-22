#include "WlanPage.hpp"
#include "box_lang.h"
#include "../Settings.hpp"
#include "SettingsUI.hpp"
#include "app_fonts.h"
#include "system_status.hpp"

#define ESP_UTILS_LOG_TAG "BS:WlanPage"
#include "esp_lib_utils.h"
#include "nvs.h"

#include <stdlib.h>

// Kiste: Liste bekannter WLANs (system_status.cpp)
extern "C" bool box_wifi_known_password(const char *ssid, char *pwd_out, size_t n);
extern "C" void box_wifi_forget(const char *ssid);
// Kiste: WireGuard switch (system_status.cpp) and state (box_service.c)
extern "C" bool box_wg_enabled(void);
extern "C" void box_wg_set_enabled(bool on);
extern "C" void box_wg_status(char *out, size_t n);

LV_IMG_DECLARE(wifi_1);
LV_IMG_DECLARE(wifi_2);
LV_IMG_DECLARE(wifi_3);
LV_IMG_DECLARE(wifi_4);

namespace esp_brookesia::apps
{
    // All printable ASCII characters are available without a rotary encoder.
    // Keep the digits one tap away and align all three maps on a ten-column grid.
    static void configure_keyboard(lv_obj_t *keyboard)
    {
        static constexpr const char *lower[] = {
            "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
            "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
            "a", "s", "d", "f", "g", "h", "j", "k", "l", "-", "\n",
            "ABC", "z", "x", "c", "v", "b", "n", "m", ".", LV_SYMBOL_BACKSPACE, "\n",
            LV_SYMBOL_CLOSE, "1#", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
        };
        static constexpr const char *upper[] = {
            "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
            "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
            "A", "S", "D", "F", "G", "H", "J", "K", "L", "_", "\n",
            "abc", "Z", "X", "C", "V", "B", "N", "M", ".", LV_SYMBOL_BACKSPACE, "\n",
            LV_SYMBOL_CLOSE, "1#", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
        };
        static constexpr const char *symbols[] = {
            "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "\n",
            "_", "-", "+", "=", "/", "\\", "|", "[", "]", ":", "\n",
            "{", "}", ";", "'", "\"", "`", "~", ",", ".", "?", "\n",
            "ABC", "<", ">", "@", "-", "_", ".", "/", ":", LV_SYMBOL_BACKSPACE, "\n",
            LV_SYMBOL_CLOSE, "abc", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
        };
        constexpr uint32_t tap = static_cast<uint32_t>(LV_BUTTONMATRIX_CTRL_NO_REPEAT) |
                                 static_cast<uint32_t>(LV_BUTTONMATRIX_CTRL_CLICK_TRIG);
        constexpr uint32_t special = tap | static_cast<uint32_t>(LV_BUTTONMATRIX_CTRL_CHECKED);
        constexpr auto key = static_cast<lv_buttonmatrix_ctrl_t>(tap | 1);
        constexpr auto action = static_cast<lv_buttonmatrix_ctrl_t>(special | 1);
        constexpr auto space = static_cast<lv_buttonmatrix_ctrl_t>(tap | 3);
        constexpr auto submit = static_cast<lv_buttonmatrix_ctrl_t>(special | 2);
        static constexpr lv_buttonmatrix_ctrl_t controls[] = {
            key, key, key, key, key, key, key, key, key, key,
            key, key, key, key, key, key, key, key, key, key,
            key, key, key, key, key, key, key, key, key, key,
            action, key, key, key, key, key, key, key, key, LV_BUTTONMATRIX_CTRL_WIDTH_1,
            action, action, action, space, action, submit
        };
        // Four newline entries and the empty terminator have no control flags.
        static_assert(sizeof(lower) == sizeof(upper) && sizeof(lower) == sizeof(symbols));
        static_assert(sizeof(lower) / sizeof(*lower) == sizeof(controls) / sizeof(*controls) + 5);
        lv_keyboard_set_map(keyboard, LV_KEYBOARD_MODE_TEXT_LOWER, lower, controls);
        lv_keyboard_set_map(keyboard, LV_KEYBOARD_MODE_TEXT_UPPER, upper, controls);
        lv_keyboard_set_map(keyboard, LV_KEYBOARD_MODE_SPECIAL, symbols, controls);
    }

    static void copy_bounded_ssid(char *destination, size_t destination_size,
                                  const uint8_t *source, size_t source_size)
    {
        if (!destination || destination_size == 0) {
            return;
        }
        const size_t source_length = source ?
                                     strnlen(reinterpret_cast<const char *>(source), source_size) : 0;
        const size_t copy_length = source_length < destination_size - 1 ?
                                   source_length : destination_size - 1;
        if (copy_length > 0) {
            memcpy(destination, source, copy_length);
        }
        destination[copy_length] = '\0';
    }

    WlanPage *WlanPage::_instance = nullptr;

    lv_obj_t *WlanPage::ta = nullptr;
    lv_obj_t *WlanPage::kb = nullptr;

    WlanPage *WlanPage::requestInstance(bool use_status_bar, bool use_navigation_bar)
    {
        if (_instance == nullptr)
        {
            _instance = new WlanPage(use_status_bar, use_navigation_bar);
        }
        return _instance;
    }

    WlanPage::WlanPage(bool use_status_bar, bool use_navigation_bar)
        : App(tr("Wi-Fi"), nullptr, true, use_status_bar, use_navigation_bar),
          page_root(nullptr), label(nullptr), list1(nullptr),
          connected_text(nullptr), conn_btn(nullptr), available_text(nullptr)
    {
        wlan_switch = nullptr;
        wifi_icon = nullptr;
        spinner = nullptr;
        password_title = nullptr;
        wifi_TaskHandle = nullptr;
        wifi_index = 0;
    }

    WlanPage::~WlanPage() {}

    bool WlanPage::run()
    {
        ESP_UTILS_LOGI("WlanPage Run");
        // Keep background producers gated until every new page object and
        // style has been constructed.
        page_active = false;
        const uint32_t generation = page_generation.fetch_add(1) + 1;
        portENTER_CRITICAL(&sta_snapshot_mux);
        sta_config_snapshot = {};
        sta_config_snapshot_valid = false;
        sta_config_snapshot_generation = generation;
        portEXIT_CRITICAL(&sta_snapshot_mux);

        brookesia::system_status::Snapshot system_snapshot = {};
        if (brookesia::system_status::get_snapshot(system_snapshot)) {
            wifi_enabled = system_snapshot.wifi_enabled;
            _nvs_param_map[NVS_KEY_WIFI_ENABLE] = system_snapshot.wifi_enabled;
        } else {
            _nvs_param_map[NVS_KEY_WIFI_ENABLE] = false;
            loadNvsParam();
            wifi_enabled = _nvs_param_map[NVS_KEY_WIFI_ENABLE];
        }

        start_wifi_events();

        app_fonts_acquire();
        CreateWifiUI();

        // Reflect the resident service state without making a potentially
        // blocking Wi-Fi driver call from the LVGL worker task.
        if (wifi_enabled) {
            // Scan once even when the resident monitor already has an IP; the
            // scan callback reads that monitor state before deciding the UI.
            Wifi_state = WIFIOPEN;
            lv_obj_add_state(wlan_switch, LV_STATE_CHECKED);
            lv_obj_add_state(wlan_switch, LV_STATE_DISABLED);
            lv_obj_remove_flag(spinner, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(list1, LV_OBJ_FLAG_HIDDEN);
        } else {
            Wifi_state = WIFICLOSE;
            lv_obj_remove_state(wlan_switch, LV_STATE_CHECKED);
            lv_obj_remove_state(wlan_switch, LV_STATE_DISABLED);
            lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(list1, LV_OBJ_FLAG_HIDDEN);
        }

        // The background task owns blocking scan/connect calls and posts UI work
        // back to LVGL with lv_async_call.
        if (wifi_TaskHandle == nullptr) {
            wifi_task_running = true;
            BaseType_t task_ret = xTaskCreate(wifi_task, "wifi_task", 6 * 1024, this, 9, &wifi_TaskHandle);
            if (task_ret != pdPASS) {
                wifi_task_running = false;
                wifi_TaskHandle = nullptr;
                ESP_UTILS_LOGE("Create Wi-Fi task failed");
                Wifi_state = WIFICLOSE;
                lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(list1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_state(wlan_switch, LV_STATE_DISABLED);
                return false;
            }
        }

        // A worker can survive page close, so explicitly wake it when the page
        // is reopened and a fresh scan is required.
        page_active = true;
        xTaskNotifyGive(wifi_TaskHandle);

        return true;
    }

    bool WlanPage::back()
    {
        ESP_UTILS_LOGI("WlanPage Back");
        if (forget_dialog.visible()) {
            lv_obj_add_flag(forget_dialog.root, LV_OBJ_FLAG_HIDDEN);
            return true;
        }
        if (kb && !lv_obj_has_flag(kb, LV_OBJ_FLAG_HIDDEN)) {
            cancel_password();
            return true;
        }

        Settings::requestInstance()->showRootPage();
        return true;
    }

    bool WlanPage::close()
    {
        ESP_UTILS_LOGI("WlanPage Close");
        page_active = false;
        page_generation.fetch_add(1);

        // Never wait for the scan task while the LVGL worker owns the GUI lock.
        // The WlanPage singleton outlives its page objects; the resident worker
        // checks page_active before posting any UI callback and is reused on the
        // next visit.
        if (wifi_TaskHandle) {
            xTaskNotifyGive(wifi_TaskHandle);
        }

        if(wifi_events_registered)
            stop_wifi_events();
        if (wg_timer != nullptr) {
            lv_timer_delete(wg_timer);
            wg_timer = nullptr;
        }
        wg_switch = nullptr;
        wg_status = nullptr;
        if (page_root != nullptr)
        {
            lv_obj_del(page_root);
            page_root = nullptr;
            label = nullptr;
            list1 = nullptr;
            connected_text = nullptr;
            conn_btn = nullptr;
            available_text = nullptr;
            wlan_switch = nullptr;
            wifi_icon = nullptr;
            spinner = nullptr;
            password_title = nullptr;
            forget_dialog = {};
            ta = nullptr;
            kb = nullptr;
            wifi_btns.clear();
            settings_ui::reset_list_styles(style_list, style_list_btn, style_list_text, style_list_btn_pressed);
            app_fonts_release();
        }

        return true;
    }


    void WlanPage::CreateWifiUI()
    {
        lv_obj_clean(lv_scr_act());

        page_root = settings_ui::create_page(lv_scr_act());

        settings_ui::init_list_styles(style_list, style_list_btn, style_list_text, style_list_btn_pressed);

        list1 = settings_ui::create_content_list(page_root);
        lv_obj_add_style(list1, &style_list, LV_PART_MAIN);

        lv_obj_t *wlan_btn = lv_list_add_button(list1, nullptr, tr("Wi-Fi"));
        lv_obj_add_style(wlan_btn, &style_list_btn, LV_PART_MAIN);
        settings_ui::use_ellipsis_for_button_label(wlan_btn);

        // A manual scan leaves the list stable while the user is selecting a network.
        lv_obj_t *rescan = lv_button_create(wlan_btn);
        lv_obj_set_size(rescan, 56, 44);
        lv_obj_set_style_bg_color(rescan, lv_color_hex(UI_PRESSED), LV_PART_MAIN);
        lv_obj_set_style_shadow_width(rescan, 0, LV_PART_MAIN);
        lv_obj_t *refresh = lv_label_create(rescan);
        lv_label_set_text(refresh, LV_SYMBOL_REFRESH);
        lv_obj_set_style_text_color(refresh, lv_color_hex(UI_ACCENT), LV_PART_MAIN);
        lv_obj_center(refresh);
        lv_obj_add_event_cb(rescan, [](lv_event_t *event) {
            auto *page = static_cast<WlanPage *>(lv_event_get_user_data(event));
            if (!page->wifi_enabled) {
                page->OpenWifi();
                return;
            }
            lv_obj_add_flag(page->list1, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(page->spinner, LV_OBJ_FLAG_HIDDEN);
            page->Wifi_state = WIFIOPEN;
            page->post_worker_command(WorkerCommand::RESCAN);
        }, LV_EVENT_CLICKED, this);

        wlan_switch = lv_switch_create(wlan_btn);
        lv_obj_set_size(wlan_switch, 64, 36);
        lv_obj_set_ext_click_area(wlan_switch, 6);
        lv_obj_set_style_bg_color(wlan_switch, lv_color_hex(UI_OFF), LV_PART_MAIN);
        lv_obj_set_style_bg_color(wlan_switch, lv_color_hex(UI_OK),
                                  static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
        lv_obj_remove_state(wlan_switch, LV_STATE_CHECKED);

        lv_obj_add_event_cb(wlan_switch, [](lv_event_t *e)
        {
            lv_obj_t *sw = static_cast<lv_obj_t *>(lv_event_get_target(e));
            bool checked = lv_obj_has_state(sw, LV_STATE_CHECKED);
            auto page = WlanPage::requestInstance();

            if (checked) page->toggleWifiUI(WIFIOPEN);
            else page->toggleWifiUI(WIFICLOSE);
        },
        LV_EVENT_VALUE_CHANGED, nullptr);

        // Let the entire row toggle Wi-Fi, including the text on the left.
        lv_obj_add_event_cb(wlan_btn, [](lv_event_t *e) {
            auto *page = static_cast<WlanPage *>(lv_event_get_user_data(e));
            if (lv_event_get_target_obj(e) != lv_event_get_current_target_obj(e) ||
                    lv_obj_has_state(page->wlan_switch, LV_STATE_DISABLED)) {
                return;
            }
            page->toggleWifiUI(lv_obj_has_state(page->wlan_switch, LV_STATE_CHECKED) ? WIFICLOSE : WIFIOPEN);
        }, LV_EVENT_CLICKED, this);

        // Kiste: WireGuard tunnel to the home network on/off, in any Wi-Fi; foreign Wi-Fi = on by itself.
        lv_obj_t *wg_btn = lv_list_add_button(list1, nullptr, "WireGuard");
        lv_obj_add_style(wg_btn, &style_list_btn, LV_PART_MAIN);
        lv_obj_set_flex_align(wg_btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        wg_status = lv_label_create(wg_btn);
        lv_label_set_long_mode(wg_status, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_flex_grow(wg_status, 1);
        lv_obj_set_style_text_align(wg_status, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_set_style_text_font(wg_status, app_font_text_20(), LV_PART_MAIN);
        lv_obj_set_style_max_height(wg_status, lv_font_get_line_height(app_font_text_20()), LV_PART_MAIN);
        lv_obj_set_style_text_color(wg_status, lv_color_hex(UI_DIM), LV_PART_MAIN);
        lv_label_set_text(wg_status, "");
        wg_switch = lv_switch_create(wg_btn);
        lv_obj_set_size(wg_switch, 64, 36);
        lv_obj_set_ext_click_area(wg_switch, 6);
        lv_obj_set_style_bg_color(wg_switch, lv_color_hex(UI_OFF), LV_PART_MAIN);
        lv_obj_set_style_bg_color(wg_switch, lv_color_hex(UI_OK),
                                  static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
        if (box_wg_enabled()) {
            lv_obj_add_state(wg_switch, LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(wg_switch, [](lv_event_t *e) {
            auto *page = static_cast<WlanPage *>(lv_event_get_user_data(e));
            box_wg_set_enabled(lv_obj_has_state(page->wg_switch, LV_STATE_CHECKED));
            wg_timer_cb(nullptr);
        }, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(wg_btn, [](lv_event_t *e) {   // the whole line is the switch
            auto *page = static_cast<WlanPage *>(lv_event_get_user_data(e));
            if (lv_event_get_target_obj(e) != lv_event_get_current_target_obj(e)) {
                return;
            }
            const bool on = !lv_obj_has_state(page->wg_switch, LV_STATE_CHECKED);
            if (on) {
                lv_obj_add_state(page->wg_switch, LV_STATE_CHECKED);
            } else {
                lv_obj_remove_state(page->wg_switch, LV_STATE_CHECKED);
            }
            box_wg_set_enabled(on);
            wg_timer_cb(nullptr);
        }, LV_EVENT_CLICKED, this);
        wg_timer = lv_timer_create(wg_timer_cb, 1000, this);
        wg_timer_cb(nullptr);

        lv_obj_update_layout(page_root);
        constexpr lv_coord_t title_top = settings_ui::CONTENT_TOP;
        constexpr lv_coord_t input_top = title_top + 32;
        constexpr lv_coord_t input_height = 52;
        constexpr lv_coord_t keyboard_top = input_top + input_height + 8;
        const lv_coord_t content_width = lv_obj_get_content_width(page_root) - 2 * settings_ui::PAGE_HORIZONTAL_MARGIN;
        const lv_coord_t keyboard_height = lv_obj_get_content_height(page_root) - keyboard_top -
                                           settings_ui::CONTENT_BOTTOM_MARGIN;
        spinner = lv_spinner_create(page_root);
        lv_obj_set_size(spinner, 64, 64);
        lv_obj_align(spinner, LV_ALIGN_CENTER, 0, 0);
        lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_arc_width(spinner, 4, LV_PART_MAIN);
        lv_obj_set_style_arc_width(spinner, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(spinner, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);

        password_title = lv_label_create(page_root);
        lv_label_set_long_mode(password_title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(password_title, content_width, 28);
        lv_obj_set_style_text_font(password_title, app_font_text_20(), LV_PART_MAIN);
        lv_obj_set_style_text_color(password_title, lv_color_hex(UI_FG), LV_PART_MAIN);
        lv_obj_align(password_title, LV_ALIGN_TOP_MID, 0, title_top);
        lv_obj_add_flag(password_title, LV_OBJ_FLAG_HIDDEN);

        ta = lv_textarea_create(page_root);
        lv_obj_add_flag(ta, LV_OBJ_FLAG_HIDDEN);
        lv_textarea_set_one_line(ta, true);
        lv_obj_set_size(ta, content_width, input_height);
        lv_obj_align(ta, LV_ALIGN_TOP_MID, 0, input_top);
        lv_textarea_set_password_mode(ta, true);
        lv_textarea_set_max_length(ta, 63);
        lv_textarea_set_password_show_time(ta, 700);
        lv_textarea_set_placeholder_text(ta, tr("Password"));
        lv_obj_set_style_bg_color(ta, lv_color_hex(UI_CARD), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(ta, lv_color_hex(UI_ACCENT), LV_PART_MAIN);
        lv_obj_set_style_border_width(ta, 2, LV_PART_MAIN);
        lv_obj_set_style_pad_ver(ta, 12, LV_PART_MAIN);
        lv_obj_set_style_radius(ta, ui_radius(10), LV_PART_MAIN);
        lv_obj_set_style_text_color(ta, lv_color_hex(UI_FG), LV_PART_MAIN);
        lv_obj_set_style_text_color(ta, lv_color_hex(UI_DIM), LV_PART_TEXTAREA_PLACEHOLDER);
        lv_obj_set_style_text_font(ta, ui_font(20), LV_PART_MAIN);
        lv_obj_set_style_text_font(ta, ui_font(20), LV_PART_TEXTAREA_PLACEHOLDER);
        lv_obj_set_style_bg_color(ta, lv_color_hex(UI_FG), LV_PART_CURSOR);
        lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, LV_PART_CURSOR);
        lv_obj_add_event_cb(ta, [](lv_event_t *event) {
            auto *page = static_cast<WlanPage *>(lv_event_get_user_data(event));
            if (strlen(lv_textarea_get_text(page->ta)) == 8) {
                lv_obj_set_style_text_color(page->password_title, lv_color_hex(UI_FG), LV_PART_MAIN);
                lv_label_set_text(page->password_title, reinterpret_cast<const char *>(page->ap_info[page->wifi_index].ssid));
            }
        }, LV_EVENT_VALUE_CHANGED, this);

        kb = lv_keyboard_create(page_root);
        lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
        configure_keyboard(kb);
        lv_obj_set_size(kb, lv_obj_get_content_width(page_root) - 16, keyboard_height);
        lv_obj_align(kb, LV_ALIGN_TOP_MID, 0, keyboard_top);
        lv_obj_set_style_pad_all(kb, 2, LV_PART_MAIN);
        lv_obj_set_style_pad_row(kb, 3, LV_PART_MAIN);
        lv_obj_set_style_pad_column(kb, 2, LV_PART_MAIN);
        lv_obj_set_style_border_width(kb, 0, LV_PART_MAIN);
        lv_obj_set_style_bg_color(kb, lv_color_hex(UI_BG), LV_PART_MAIN);
        lv_obj_set_style_bg_color(kb, lv_color_hex(UI_PRESSED), LV_PART_ITEMS);
        lv_obj_set_style_bg_color(kb, lv_color_hex(UI_OFF), static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
        lv_obj_set_style_bg_color(kb, lv_color_hex(UI_ACCENT), static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_PRESSED));
        lv_obj_set_style_text_color(kb, lv_color_hex(UI_FG), LV_PART_ITEMS);
        lv_obj_set_style_text_color(kb, lv_color_hex(UI_FG),
                                    static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
        lv_obj_set_style_text_font(kb, ui_font(16), LV_PART_ITEMS);
        lv_obj_set_style_border_width(kb, 0, LV_PART_ITEMS);
        lv_obj_set_style_radius(kb, ui_radius(8), LV_PART_ITEMS);
        lv_keyboard_set_textarea(kb, ta);
        lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_READY, this);
        lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_CANCEL, this);
    }

    // Kiste: WireGuard state every second (runs in the LVGL task, only texts)
    void WlanPage::wg_timer_cb(lv_timer_t *timer)
    {
        (void)timer;
        WlanPage *page = _instance;
        if (!page || !page->wg_status) {
            return;
        }
        char text[48];
        box_wg_status(text, sizeof(text));
        if (strcmp(lv_label_get_text(page->wg_status), tr(text)) != 0) {
            lv_label_set_text(page->wg_status, tr(text));
        }
        // the switch follows the state (goes on by itself when changing to a foreign Wi-Fi)
        if (page->wg_switch && box_wg_enabled() != lv_obj_has_state(page->wg_switch, LV_STATE_CHECKED)) {
            if (box_wg_enabled()) {
                lv_obj_add_state(page->wg_switch, LV_STATE_CHECKED);
            } else {
                lv_obj_remove_state(page->wg_switch, LV_STATE_CHECKED);
            }
        }
        // keep the line "connected Wi-Fi" up to date with the network really connected
        brookesia::system_status::Snapshot snap = {};
        if (page->conn_btn && page->connected_text && !lv_obj_has_flag(page->conn_btn, LV_OBJ_FLAG_HIDDEN) &&
                brookesia::system_status::get_snapshot(snap) && snap.wifi_connected && snap.wifi_ssid[0] &&
                (strcmp(page->wifi_ssid, snap.wifi_ssid) != 0 ||
                 strcmp(lv_label_get_text(page->connected_text), tr("Connected to")) != 0)) {
            strlcpy(page->wifi_ssid, snap.wifi_ssid, sizeof(page->wifi_ssid));
            lv_list_set_button_text(page->list1, page->conn_btn, page->wifi_ssid);
            lv_label_set_text(page->connected_text, tr("Connected to"));
        }
    }

    bool WlanPage::OpenWifi()
    {
        ESP_UTILS_LOGI("WlanPage OpenWifi");

        if (!wifi_events_registered) start_wifi_events();

        // Driver start/stop and NVS commits can wait on the resident monitor.
        // Queue them to wifi_task so this LVGL event callback always returns.
        wifi_enabled = true;
        Wifi_state = WIFIOPEN;
        _nvs_param_map[NVS_KEY_WIFI_ENABLE] = true;

        if (wlan_switch) {
            lv_obj_add_state(wlan_switch, LV_STATE_CHECKED);
            lv_obj_add_state(wlan_switch, LV_STATE_DISABLED);
        }
        if (spinner) {
            lv_obj_remove_flag(spinner, LV_OBJ_FLAG_HIDDEN);
        }
        if (list1) {
            lv_obj_add_flag(list1, LV_OBJ_FLAG_HIDDEN);
        }

        post_worker_command(WorkerCommand::ENABLE);
        return true;
    }

    bool WlanPage::CloseWifi()
    {
        ESP_UTILS_LOGI("WlanPage CloseWifi");
        Wifi_state = WIFICLOSE;
        wifi_enabled = false;
        _nvs_param_map[NVS_KEY_WIFI_ENABLE] = false;

        if (wlan_switch) {
            lv_obj_remove_state(wlan_switch, LV_STATE_CHECKED);
            lv_obj_remove_state(wlan_switch, LV_STATE_DISABLED);
        }
        if (spinner) {
            lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
        }
        if (list1) {
            lv_obj_remove_flag(list1, LV_OBJ_FLAG_HIDDEN);
        }

        if (connected_text)
            lv_obj_add_flag(connected_text, LV_OBJ_FLAG_HIDDEN);
        if (conn_btn)
            lv_obj_add_flag(conn_btn, LV_OBJ_FLAG_HIDDEN);
        if (available_text)
            lv_obj_add_flag(available_text, LV_OBJ_FLAG_HIDDEN);
        for (auto btn : wifi_btns)
        {
            if (btn)
                lv_obj_add_flag(btn, LV_OBJ_FLAG_HIDDEN);
        }

        post_worker_command(WorkerCommand::DISABLE);
        return true;
    }

    void WlanPage::toggleWifiUI(WifiState visible)
    {
        if (visible == WIFIOPEN)
        {
            _nvs_param_map[NVS_KEY_WIFI_ENABLE] = true;
            printf("WIFIOPEN \r\n");
            OpenWifi();
        }
        else if(visible == WIFICLOSE) {
            printf("WIFICLOSE \r\n");
            _nvs_param_map[NVS_KEY_WIFI_ENABLE] = false;
            CloseWifi();
        }
    }
    // Runs on the LVGL thread after Wi-Fi state changes.
    void WlanPage::wifi_state_cb(void *param)
    {
        WlanPage *self = static_cast<WlanPage *>(param);
        if (!self || !self->page_active || !self->list1) {
            return;
        }
        // A delayed connection event must not hide a newer scan or password form.
        const auto state = self->Wifi_state.load();
        if (state == WIFIOPEN || state == WIFISCAN || state == CONNECTING) {
            return;
        }
        if (self->kb && !lv_obj_has_flag(self->kb, LV_OBJ_FLAG_HIDDEN)) {
            return;
        }
        if (self->ta) {
            lv_obj_add_flag(self->ta, LV_OBJ_FLAG_HIDDEN);
        }
        if (self->password_title) {
            lv_obj_add_flag(self->password_title, LV_OBJ_FLAG_HIDDEN);
        }
        if (self->spinner) {
            lv_obj_add_flag(self->spinner, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_flag(self->list1, LV_OBJ_FLAG_HIDDEN);
        if (self->wlan_switch) {
            lv_obj_remove_state(self->wlan_switch, LV_STATE_DISABLED);
            if (self->Wifi_state == WIFICLOSE) {
                lv_obj_remove_state(self->wlan_switch, LV_STATE_CHECKED);
            } else {
                lv_obj_add_state(self->wlan_switch, LV_STATE_CHECKED);
            }
        }


        if (!create_session_timer(self->wifi_sta_cb, 100, self)) {
            ESP_UTILS_LOGW("Create Wi-Fi state refresh timer failed");
        }
    }

    void WlanPage::begin_connection(const char *password)
    {
        const auto &ap = ap_info[wifi_index];
        copy_bounded_ssid(wifi_ssid, sizeof(wifi_ssid), ap.ssid, sizeof(ap.ssid));
        strlcpy(wifi_pwd, password, sizeof(wifi_pwd));
        lv_textarea_set_text(ta, "");
        lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ta, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(password_title, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(spinner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_state(wlan_switch, LV_STATE_DISABLED);
        lv_obj_add_flag(list1, LV_OBJ_FLAG_HIDDEN);
        Wifi_state = CONNECTING;
        post_worker_command(WorkerCommand::CONNECT);
    }

    void WlanPage::wifi_btn_cb(lv_event_t *event)
    {
        auto *page = static_cast<WlanPage *>(lv_event_get_user_data(event));
        lv_obj_t *button = lv_event_get_current_target_obj(event);
        const auto index = reinterpret_cast<uintptr_t>(lv_obj_get_user_data(button));
        if (!page->page_active || index >= page->scanned_ap_count || index >= DEFAULT_SCAN_LIST_SIZE) {
            return;
        }
        page->wifi_index = static_cast<int>(index);
        const auto &ap = page->ap_info[index];
        if (ap.authmode == WIFI_AUTH_OPEN) {
            page->begin_connection("");
            return;
        }
        // Kiste: known network without asking for the password
        static char known_pwd[65];
        if (box_wifi_known_password(reinterpret_cast<const char *>(ap.ssid), known_pwd, sizeof(known_pwd))) {
            page->begin_connection(known_pwd);
            return;
        }

        lv_obj_set_style_text_color(page->password_title, lv_color_hex(UI_FG), LV_PART_MAIN);
        lv_label_set_text(page->password_title, reinterpret_cast<const char *>(ap.ssid));
        lv_obj_remove_flag(page->password_title, LV_OBJ_FLAG_HIDDEN);
        lv_textarea_set_text(ta, "");
        lv_obj_add_flag(page->list1, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(ta, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_state(ta, LV_STATE_FOCUSED);
        lv_obj_remove_flag(kb, LV_OBJ_FLAG_HIDDEN);
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    }

    void WlanPage::show_forget_dialog()
    {
        if (forget_dialog.root == nullptr) {
            forget_dialog = settings_ui::create_confirmation(
                page_root, tr("Remove this Wi-Fi?"), 
                tr("The Kiste forgets this Wi-Fi and its password. To connect again, tap it in the list and enter the password."), tr("Remove"), [](lv_event_t *event) {
                    auto *page = static_cast<WlanPage *>(lv_event_get_user_data(event));
                    lv_obj_add_flag(page->forget_dialog.root, LV_OBJ_FLAG_HIDDEN);
                    if (lv_event_get_current_target_obj(event) == page->forget_dialog.confirm) {
                        page->Wifi_state = WIFIOPEN;
                        page->wifi_ssid[0] = '\0';
                        lv_obj_remove_flag(page->spinner, LV_OBJ_FLAG_HIDDEN);
                        lv_obj_add_flag(page->list1, LV_OBJ_FLAG_HIDDEN);
                        page->post_worker_command(WorkerCommand::FORGET);
                    }
                }, this);
            lv_obj_set_style_text_font(forget_dialog.feedback, app_font_text_20(), LV_PART_MAIN);
        }
        lv_label_set_text(forget_dialog.feedback, wifi_ssid);
        lv_obj_remove_flag(forget_dialog.root, LV_OBJ_FLAG_HIDDEN);
    }

    // Rebuilds the connected/available AP list after a background scan completes.
    void WlanPage::wifi_scan_cb(lv_timer_t * timer) {
        WlanPage *self = nullptr;
        uint32_t generation = 0;
        if (!consume_timer_context(timer, &self, &generation) ||
                !self->page_active || self->page_generation.load() != generation ||
                !self->wifi_enabled || !self->list1) {
            return;
        }

        if (self->connected_text) {
            lv_obj_del(self->connected_text);
            self->connected_text = nullptr;
        }
        if (self->conn_btn) {
            lv_obj_del(self->conn_btn);
            self->conn_btn = nullptr;
            self->wifi_icon = nullptr;
        }
        if (self->available_text) {
            lv_obj_del(self->available_text);
            self->available_text = nullptr;
        }
        for (auto btn : self->wifi_btns) {
            if (btn) {
                lv_obj_del(btn);
            }
        }
        self->wifi_btns.clear();

        // Connected WLAN
        self->connected_text = lv_list_add_text(self->list1, tr("Connected to"));
        lv_obj_add_style(self->connected_text, &self->style_list_text, LV_PART_MAIN);
        lv_obj_add_flag(self->connected_text, LV_OBJ_FLAG_HIDDEN);

        self->conn_btn = lv_list_add_button(self->list1, nullptr, "SSID");
        lv_obj_add_style(self->conn_btn, &self->style_list_btn, LV_PART_MAIN);
        settings_ui::use_ellipsis_for_button_label(self->conn_btn);
        lv_obj_set_style_text_font(self->conn_btn, app_font_text_20(), LV_PART_MAIN);
        lv_obj_set_style_max_height(settings_ui::get_button_label(self->conn_btn),
                                    lv_font_get_line_height(app_font_text_20()), LV_PART_MAIN);
        lv_obj_add_flag(self->conn_btn, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_style(self->conn_btn, &self->style_list_btn_pressed, LV_STATE_PRESSED);
        lv_obj_add_event_cb(self->conn_btn, [](lv_event_t *event) {
            static_cast<WlanPage *>(lv_event_get_user_data(event))->show_forget_dialog();
        }, LV_EVENT_CLICKED, self);

        self->wifi_icon = lv_label_create(self->conn_btn);
        lv_label_set_text(self->wifi_icon, LV_SYMBOL_TRASH);
        lv_obj_set_style_text_font(self->wifi_icon, ui_font(24), LV_PART_MAIN);
        // Available WLAN
        self->available_text = lv_list_add_text(self->list1, tr("Networks nearby"));
        lv_obj_add_style(self->available_text, &self->style_list_text, LV_PART_MAIN);

        uint16_t display_count = self->scanned_ap_count;
        if (display_count > DEFAULT_SCAN_LIST_SIZE) {
            display_count = DEFAULT_SCAN_LIST_SIZE;
        }

        for (int i = 0; i < display_count; i++)
        {
            if (self->ap_info[i].ssid[0] == '\0') {
                continue;
            }
            lv_obj_t *wifi_btn = lv_list_add_button(self->list1, nullptr, (const char *)self->ap_info[i].ssid);
            lv_obj_add_style(wifi_btn, &self->style_list_btn, LV_PART_MAIN);
            lv_obj_add_style(wifi_btn, &self->style_list_btn_pressed, LV_STATE_PRESSED);
            settings_ui::use_ellipsis_for_button_label(wifi_btn);
            lv_obj_set_style_text_font(wifi_btn, app_font_text_20(), LV_PART_MAIN);
            lv_obj_set_style_max_height(settings_ui::get_button_label(wifi_btn),
                                        lv_font_get_line_height(app_font_text_20()), LV_PART_MAIN);

            lv_obj_t *security = lv_label_create(wifi_btn);
            lv_obj_set_style_text_font(security, ui_font(16), LV_PART_MAIN);
            lv_obj_set_style_text_color(security, lv_color_hex(UI_DIM), LV_PART_MAIN);
            lv_label_set_text(security, self->ap_info[i].authmode == WIFI_AUTH_OPEN ? tr("Open") : tr("Protected"));

            lv_obj_t *icon = lv_image_create(wifi_btn);
            const int rssi = self->ap_info[i].rssi;
            lv_obj_set_style_image_recolor(icon, lv_color_hex(UI_FG), LV_PART_MAIN);   // the pictures are white
            lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, LV_PART_MAIN);
            lv_image_set_src(icon, rssi > -50 ? &wifi_4 : rssi > -65 ? &wifi_3 : rssi > -75 ? &wifi_2 : &wifi_1);
            lv_obj_set_user_data(wifi_btn, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
            lv_obj_add_event_cb(wifi_btn, wifi_btn_cb, LV_EVENT_CLICKED, self);
            self->wifi_btns.push_back(wifi_btn);
        }

        if (self->wifi_btns.empty()) {
            lv_label_set_text(self->available_text, self->scan_failed
                ? tr("The search failed. Tap refresh to try again.")
                : tr("No Wi-Fi found. Tap refresh to try again."));
        }
        lv_obj_remove_state(self->wlan_switch, LV_STATE_DISABLED);
        lv_obj_add_flag(self->spinner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(self->list1, LV_OBJ_FLAG_HIDDEN);

        wifi_config_t wifi_config = {};
        bool config_valid = false;
        portENTER_CRITICAL(&self->sta_snapshot_mux);
        if (self->sta_config_snapshot_valid &&
                self->sta_config_snapshot_generation == generation) {
            wifi_config = self->sta_config_snapshot;
            config_valid = true;
        }
        portEXIT_CRITICAL(&self->sta_snapshot_mux);
        const bool has_stored_ssid = config_valid && wifi_config.sta.ssid[0] != '\0';
        brookesia::system_status::Snapshot snapshot = {};
        const bool connected = brookesia::system_status::get_snapshot(snapshot) &&
                               snapshot.wifi_connected;
        self->Wifi_state = connected ? CONNECTED : DISCONNECT;
        if (connected && snapshot.wifi_ssid[0]) {   // Kiste: show the network really connected
            lv_label_set_text(self->connected_text, tr("Connected to"));
            strlcpy(self->wifi_ssid, snapshot.wifi_ssid, sizeof(self->wifi_ssid));
            lv_obj_remove_flag(self->connected_text, LV_OBJ_FLAG_HIDDEN);
            lv_list_set_button_text(self->list1, self->conn_btn, self->wifi_ssid);
            lv_obj_remove_flag(self->conn_btn, LV_OBJ_FLAG_HIDDEN);
        } else if (has_stored_ssid) {
            lv_label_set_text(self->connected_text, connected ? tr("Connected to") : tr("Stored Wi-Fi"));
            copy_bounded_ssid(self->wifi_ssid, sizeof(self->wifi_ssid),
                              wifi_config.sta.ssid, sizeof(wifi_config.sta.ssid));
            lv_obj_remove_flag(self->connected_text, LV_OBJ_FLAG_HIDDEN);
            lv_list_set_button_text(self->list1, self->conn_btn, self->wifi_ssid);
            lv_obj_remove_flag(self->conn_btn, LV_OBJ_FLAG_HIDDEN);
        } else {
            self->wifi_ssid[0] = '\0';
        }
        ESP_UTILS_LOGI("WLAN list ready: APs=%u connected=%d state=%d",
                       static_cast<unsigned>(display_count), connected,
                       static_cast<int>(self->Wifi_state.load()));
    }

    // One-shot UI refresh after a connect attempt completes or times out.
    void WlanPage::wifi_sta_cb(lv_timer_t * timer) {
        WlanPage *self = nullptr;
        uint32_t generation = 0;
        if (!consume_timer_context(timer, &self, &generation) ||
                !self->page_active || self->page_generation.load() != generation ||
                self->Wifi_state == WIFIOPEN || self->Wifi_state == WIFISCAN ||
                !self->list1 || !self->connected_text || !self->conn_btn ||
                !self->wifi_icon || !lv_obj_has_flag(self->kb, LV_OBJ_FLAG_HIDDEN)) {
            return;
        }
        if (!self->wifi_enabled || self->wifi_ssid[0] == '\0') {
            lv_obj_add_flag(self->connected_text, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(self->conn_btn, LV_OBJ_FLAG_HIDDEN);
            return;
        }

        // Kiste: after a change show the network really connected, not the one tapped
        // (if the change fails, the box connects to a known network again)
        brookesia::system_status::Snapshot snapshot = {};
        const bool connected = brookesia::system_status::get_snapshot(snapshot) && snapshot.wifi_connected &&
                               snapshot.wifi_ssid[0];
        if (connected) {
            strlcpy(self->wifi_ssid, snapshot.wifi_ssid, sizeof(self->wifi_ssid));
        }
        lv_obj_remove_flag(self->connected_text, LV_OBJ_FLAG_HIDDEN);
        lv_list_set_button_text(self->list1, self->conn_btn, self->wifi_ssid);
        lv_label_set_text(self->connected_text,
                          connected ? tr("Connected to") : tr("Stored Wi-Fi (not connected)"));
        lv_obj_remove_flag(self->conn_btn, LV_OBJ_FLAG_HIDDEN);
    }

    void WlanPage::cancel_password()
    {
        lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ta, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(password_title, LV_OBJ_FLAG_HIDDEN);
        lv_textarea_set_text(ta, "");
        lv_obj_remove_flag(list1, LV_OBJ_FLAG_HIDDEN);
    }

    void WlanPage::kb_event_cb(lv_event_t *e)
    {
        auto *self = static_cast<WlanPage *>(lv_event_get_user_data(e));
        if (lv_event_get_code(e) == LV_EVENT_CANCEL) {
            self->cancel_password();
            return;
        }

        const char *password = lv_textarea_get_text(ta);
        if (strlen(password) < 8) {
            lv_label_set_text(self->password_title, tr("At least 8 characters"));
            lv_obj_set_style_text_color(self->password_title, lv_color_hex(UI_WARN), LV_PART_MAIN);
            return;
        }
        self->begin_connection(password);
    }

    // ESP event loop callback. UI work is deferred with lv_async_call because the
    // event loop does not run on the LVGL task.
    bool WlanPage::queue_lvgl_async(lv_async_cb_t callback, void *param,
                                    uint32_t generation)
    {
        auto *self = static_cast<WlanPage *>(param);
        if (self == nullptr || callback == nullptr || !self->page_active) {
            return false;
        }

        const uint32_t target_generation = generation != 0 ? generation :
                                           self->page_generation.load();
        if (self->page_generation.load() != target_generation) {
            return false;
        }

        auto *context = static_cast<async_context_t *>(malloc(sizeof(async_context_t)));
        if (!context) {
            ESP_UTILS_LOGW("Allocate Wi-Fi async context failed");
            return false;
        }
        context->self = self;
        context->generation = target_generation;
        context->callback = callback;

        // Producers never wait indefinitely for a busy GUI. page_active is
        // checked again after the bounded lock to cover concurrent page close.
        auto &lock = gui::LvLock::getInstance();
        if (!lock.lock(50)) {
            free(context);
            return false;
        }

        lv_result_t result = LV_RESULT_INVALID;
        if (self->page_active && self->page_generation.load() == target_generation) {
            result = lv_async_call(guarded_async_cb, context);
        }
        lock.unlock();

        if (result != LV_RESULT_OK) {
            free(context);
        }
        if (result != LV_RESULT_OK && self->page_active) {
            ESP_UTILS_LOGW("Queue LVGL async callback failed");
            return false;
        }
        return result == LV_RESULT_OK;
    }

    bool WlanPage::queue_lvgl_async_from_gui(lv_async_cb_t callback, WlanPage *self)
    {
        if (!self || !callback || !self->page_active) {
            return false;
        }
        auto *context = static_cast<async_context_t *>(malloc(sizeof(async_context_t)));
        if (!context) {
            return false;
        }
        context->self = self;
        context->generation = self->page_generation.load();
        context->callback = callback;
        const lv_result_t result = lv_async_call(guarded_async_cb, context);
        if (result != LV_RESULT_OK) {
            free(context);
        }
        return result == LV_RESULT_OK;
    }

    void WlanPage::guarded_async_cb(void *param)
    {
        auto *context = static_cast<async_context_t *>(param);
        if (!context) {
            return;
        }
        WlanPage *self = context->self;
        const uint32_t generation = context->generation;
        const lv_async_cb_t callback = context->callback;
        free(context);

        if (self && callback && self->page_active &&
                self->page_generation.load() == generation) {
            callback(self);
        }
    }

    lv_timer_t *WlanPage::create_session_timer(lv_timer_cb_t callback, uint32_t period_ms,
                                                WlanPage *self)
    {
        if (!self || !callback || !self->page_active) {
            return nullptr;
        }
        auto *context = static_cast<timer_context_t *>(malloc(sizeof(timer_context_t)));
        if (!context) {
            return nullptr;
        }
        context->self = self;
        context->generation = self->page_generation.load();
        lv_timer_t *timer = lv_timer_create(callback, period_ms, context);
        if (!timer) {
            free(context);
            return nullptr;
        }
        lv_timer_set_repeat_count(timer, 1);
        return timer;
    }

    bool WlanPage::consume_timer_context(lv_timer_t *timer, WlanPage **self,
                                         uint32_t *generation)
    {
        if (!timer || !self || !generation) {
            return false;
        }
        auto *context = static_cast<timer_context_t *>(lv_timer_get_user_data(timer));
        if (!context) {
            return false;
        }
        *self = context->self;
        *generation = context->generation;
        lv_timer_set_user_data(timer, nullptr);
        free(context);
        return *self != nullptr;
    }

    void WlanPage::post_worker_command(WorkerCommand command)
    {
        pending_command.store(command);
        if (wifi_TaskHandle) {
            xTaskNotifyGive(wifi_TaskHandle);
        }
    }

    void WlanPage::wifi_event_handler(void *arg, esp_event_base_t event_base,\
                                int32_t event_id, void *event_data)
    {
        WlanPage *self = static_cast<WlanPage *>(arg);
        if (!self || !self->page_active || !self->wifi_enabled) {
            return;
        }

        WifiState next;
        if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
            const auto *info = static_cast<const wifi_event_sta_disconnected_t *>(event_data);
            if (info && info->reason == WIFI_REASON_ASSOC_LEAVE) {
                return; // Intentional disconnect before switching networks.
            }
            next = DISCONNECT;
        } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
            next = CONNECTED;
        } else {
            return;
        }

        // While a scan owns the page, only its completion can reveal the
        // list. It reads the latest connection state from the monitor.
        auto state = self->Wifi_state.load();
        if (state == WIFICLOSE || state == WIFIOPEN || state == WIFISCAN ||
                state == next || self->pending_command.load() == WorkerCommand::CONNECT) {
            return;
        }
        if (self->Wifi_state.compare_exchange_strong(state, next)) {
            queue_lvgl_async(wifi_state_cb, self);
        }
    }

    void WlanPage::start_wifi_events() {
        if (wifi_events_registered) {
            return;
        }
        // Register the Wi-Fi event handler
        esp_err_t ret = esp_event_handler_register(WIFI_EVENT,
                                                   ESP_EVENT_ANY_ID,
                                                   &wifi_event_handler,
                                                   this);
        if (ret != ESP_OK) {
            ESP_UTILS_LOGW("Register Wi-Fi event handler failed: %s", esp_err_to_name(ret));
            return;
        }

        ret = esp_event_handler_register(IP_EVENT,
                                         IP_EVENT_STA_GOT_IP,
                                         &wifi_event_handler,
                                         this);
        if (ret != ESP_OK) {
            ESP_UTILS_LOGW("Register IP event handler failed: %s", esp_err_to_name(ret));
            esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler);
            return;
        }

        wifi_events_registered = true;
        ESP_UTILS_LOGI("Wi-Fi event handler registered.\n");
    }

    void WlanPage::stop_wifi_events() {
        esp_err_t ret = esp_event_handler_unregister(WIFI_EVENT,
                                                    ESP_EVENT_ANY_ID,
                                                    &wifi_event_handler);
        if (ret != ESP_OK)
            ESP_UTILS_LOGI("Wi-Fi event handler unregistered Faile.\n");


        ret = esp_event_handler_unregister(IP_EVENT,
                                                    IP_EVENT_STA_GOT_IP,
                                                    &wifi_event_handler);
        if (ret != ESP_OK)
            ESP_UTILS_LOGI("IP event handler unregistered Faile.\n");

        wifi_events_registered = false;
        ESP_UTILS_LOGI("Wi-Fi event handler unregistered.\n");
    }

    // Background Wi-Fi worker. It serializes scan and connect operations so the UI
    // thread is never blocked by esp_wifi_scan_start(..., true).
    void WlanPage::wifi_task(void *arg)
    {
        WlanPage *self = static_cast<WlanPage*>(arg);
        if (!self) return;

        TickType_t connect_started = 0;
        while (self->wifi_task_running)
        {
            const WorkerCommand command = self->pending_command.exchange(WorkerCommand::NONE);
            if (command == WorkerCommand::ENABLE) {
                const esp_err_t ret = brookesia::system_status::set_wifi_enabled(true);
                if (ret != ESP_OK) {
                    ESP_UTILS_LOGW("Enable resident Wi-Fi service failed: %s", esp_err_to_name(ret));
                    self->wifi_enabled = false;
                    self->Wifi_state = WIFICLOSE;
                    queue_lvgl_async(wifi_state_cb, self);
                } else if (self->wifi_enabled.load()) {
                    self->Wifi_state = WIFIOPEN;
                }
            } else if (command == WorkerCommand::DISABLE) {
                const esp_err_t ret = brookesia::system_status::set_wifi_enabled(false);
                if (ret != ESP_OK) {
                    ESP_UTILS_LOGW("Disable resident Wi-Fi service failed: %s", esp_err_to_name(ret));
                }
                self->Wifi_state = WIFICLOSE;
            } else if (command == WorkerCommand::RESCAN && self->wifi_enabled.load()) {
                self->Wifi_state = WIFIOPEN;
            } else if (command == WorkerCommand::FORGET) {
                // Kiste: remove the current network from the list of known ones, too
                wifi_config_t current = {};
                if (esp_wifi_get_config(WIFI_IF_STA, &current) == ESP_OK && current.sta.ssid[0]) {
                    char forget_ssid[33] = {};
                    memcpy(forget_ssid, current.sta.ssid, sizeof(current.sta.ssid));
                    box_wifi_forget(forget_ssid);
                }
                esp_err_t ret = brookesia::system_status::set_wifi_enabled(false);
                if (ret == ESP_OK) {
                    // Only remove the saved station credentials.
                    wifi_config_t empty = {};
                    ret = esp_wifi_set_config(WIFI_IF_STA, &empty);
                }
                if (ret == ESP_OK && self->wifi_enabled.load()) {
                    ret = brookesia::system_status::set_wifi_enabled(true);
                }
                if (ret != ESP_OK) {
                    ESP_UTILS_LOGW("Forget saved Wi-Fi network failed: %s", esp_err_to_name(ret));
                    self->wifi_enabled = false;
                    self->Wifi_state = WIFICLOSE;
                    queue_lvgl_async(wifi_state_cb, self);
                } else if (self->wifi_enabled.load()) {
                    self->Wifi_state = WIFIOPEN;
                }
            }

            if (self->page_active && self->wifi_enabled && self->Wifi_state == WIFIOPEN) {
                const uint32_t scan_generation = self->page_generation.load();
                self->Wifi_state = WIFISCAN;
                uint16_t number = DEFAULT_SCAN_LIST_SIZE;
                const esp_err_t ret = brookesia::system_status::scan_wifi(self->ap_info, number);
                self->scan_failed = ret != ESP_OK;
                self->scanned_ap_count = number;
                if (ret != ESP_OK) {
                    ESP_UTILS_LOGW("Wi-Fi scan failed: %s", esp_err_to_name(ret));
                }
                // Even on failure, rebuild the saved row and the refresh
                // control. An unreachable router must still be forgettable.
                // Driver access stays in the resident worker. Publish a bounded
                // copy so the LVGL timer only reads application-owned memory.
                wifi_config_t sta_config = {};
                const esp_err_t config_result = esp_wifi_get_config(WIFI_IF_STA, &sta_config);
                portENTER_CRITICAL(&self->sta_snapshot_mux);
                self->sta_config_snapshot_generation = scan_generation;
                self->sta_config_snapshot_valid = config_result == ESP_OK;
                if (config_result == ESP_OK) {
                    self->sta_config_snapshot = sta_config;
                } else {
                    self->sta_config_snapshot = {};
                }
                portEXIT_CRITICAL(&self->sta_snapshot_mux);
                if (config_result != ESP_OK) {
                    ESP_UTILS_LOGW("esp_wifi_get_config failed: %s",
                                   esp_err_to_name(config_result));
                }

                if (self->page_active &&
                        self->page_generation.load() == scan_generation &&
                        self->wifi_enabled && self->Wifi_state != WIFICLOSE) {
                    const bool queued = queue_lvgl_async([](void *param) {
                        auto page = static_cast<WlanPage *>(param);
                        if (!page || !page->page_active || !page->list1) {
                            return;
                        }
                        if (!create_session_timer(page->wifi_scan_cb, 20, page)) {
                            ESP_UTILS_LOGW("Create Wi-Fi scan refresh timer failed");
                            page->Wifi_state = WIFIOPEN;
                        }
                    }, self, scan_generation);
                    if (!queued) {
                        ESP_UTILS_LOGW("Queue Wi-Fi scan UI refresh failed; retrying");
                        self->Wifi_state = WIFIOPEN;
                    }
                }
            }

            if (command == WorkerCommand::CONNECT && self->wifi_enabled && self->wifi_ssid[0] != '\0')
            {

                wifi_config_t wifi_config = {};
                const size_t ssid_length = strnlen(self->wifi_ssid, sizeof(self->wifi_ssid));
                memcpy(wifi_config.sta.ssid, self->wifi_ssid,
                       ssid_length < sizeof(wifi_config.sta.ssid) ?
                       ssid_length : sizeof(wifi_config.sta.ssid));
                strlcpy((char *)wifi_config.sta.password, self->wifi_pwd, sizeof(wifi_config.sta.password));
                wifi_config.sta.threshold.authmode = self->ap_info[self->wifi_index].authmode;

                // The resident service serializes configuration and reconnects
                // even after this page is closed.
                connect_started = xTaskGetTickCount();
                esp_err_t ret = brookesia::system_status::connect_wifi(wifi_config);
                if (ret != ESP_OK) {
                    ESP_UTILS_LOGW("Connect WiFi failed: %s", esp_err_to_name(ret));
                    if (self->wifi_enabled.load()) {
                        self->Wifi_state = DISCONNECT;
                        queue_lvgl_async(wifi_state_cb, self);
                    }
                }
            }

            // A missing DHCP response must not leave the whole list hidden.
            if (self->page_active && self->Wifi_state == CONNECTING &&
                    xTaskGetTickCount() - connect_started >= pdMS_TO_TICKS(15000)) {
                WifiState expected = CONNECTING;
                if (self->Wifi_state.compare_exchange_strong(expected, DISCONNECT)) {
                    queue_lvgl_async(wifi_state_cb, self);
                }
            }

            // Sleep indefinitely when the page is closed. run() and command
            // producers notify this persistent worker when more work arrives.
            const TickType_t wait_ticks = self->page_active
                                          ? pdMS_TO_TICKS(100) : portMAX_DELAY;
            ulTaskNotifyTake(pdTRUE, wait_ticks);
        }

        self->wifi_TaskHandle = nullptr;
        vTaskDelete(NULL);
    }

    // Load or create persisted page settings.
    bool WlanPage::loadNvsParam(void)
    {
        nvs_handle_t nvs_handle;
        esp_err_t err = nvs_open(NVS_STORAGE_NAMESPACE, NVS_READWRITE, &nvs_handle);
        if (err != ESP_OK) {
            ESP_LOGE("NVS", "Error (%s) opening NVS handle!", esp_err_to_name(err));
            return false;
        }

        for (auto& key_value : _nvs_param_map) {
            int32_t val = key_value.second;
            err = nvs_get_i32(nvs_handle, key_value.first.c_str(), &val);
            if (err == ESP_OK) {
                key_value.second = val;
                ESP_LOGI("NVS", "Load %s: %ld", key_value.first.c_str(), key_value.second);
            } else if (err == ESP_ERR_NVS_NOT_FOUND) {
                err = nvs_set_i32(nvs_handle, key_value.first.c_str(), val);
                if (err != ESP_OK) {
                    ESP_LOGE("NVS", "Error (%s) setting default for %s", esp_err_to_name(err), key_value.first.c_str());
                    nvs_close(nvs_handle);
                    return false;
                }
                ESP_LOGW("NVS", "Key %s not found, set default: %ld", key_value.first.c_str(), val);
            } else {
                ESP_LOGE("NVS", "Error (%s) reading key %s", esp_err_to_name(err), key_value.first.c_str());
                nvs_close(nvs_handle);
                return false;
            }
        }

        err = nvs_commit(nvs_handle);
        if (err != ESP_OK) {
            ESP_LOGE("NVS", "Error (%s) committing NVS changes", esp_err_to_name(err));
            nvs_close(nvs_handle);
            return false;
        }

        nvs_close(nvs_handle);
        return true;
    }

    bool WlanPage::setNvsParam(std::string key, int value)
    {
        nvs_handle_t nvs_handle;
        esp_err_t err = nvs_open(NVS_STORAGE_NAMESPACE, NVS_READWRITE, &nvs_handle);
        if (err != ESP_OK) {
            ESP_LOGE("NVS", "Error (%s) opening NVS handle!", esp_err_to_name(err));
            return false;
        }

        int32_t v = value;
        err = nvs_set_i32(nvs_handle, key.c_str(), v);
        if (err != ESP_OK) {
            ESP_LOGE("NVS", "Error (%s) setting %s", esp_err_to_name(err), key.c_str());
            nvs_close(nvs_handle);
            return false;
        }

        err = nvs_commit(nvs_handle);
        if (err != ESP_OK) {
            ESP_LOGE("NVS", "Error (%s) committing NVS changes", esp_err_to_name(err));
            nvs_close(nvs_handle);
            return false;
        }

        ESP_LOGI("NVS", "Set %s = %d", key.c_str(), value);
        nvs_close(nvs_handle);
        return true;
    }
} // namespace esp_brookesia::apps
