#include "SoundPage.hpp"
#include "box_config.h"
#include "box_lang.h"
#include "SettingsUI.hpp"
#include "esp_log.h"
#include "../Settings.hpp"

#define ESP_UTILS_LOG_TAG "BS:SoundPage"
#include "esp_lib_utils.h"

namespace esp_brookesia::apps
{
    SoundPage *SoundPage::_instance = nullptr;

    SoundPage *SoundPage::requestInstance(bool use_status_bar, bool use_navigation_bar)
    {
        if (_instance == nullptr)
        {
            _instance = new SoundPage(use_status_bar, use_navigation_bar);
        }
        return _instance;
    }

    SoundPage::SoundPage(bool use_status_bar, bool use_navigation_bar)
        : App("Sound", nullptr, true, use_status_bar, use_navigation_bar),
          page_root(nullptr), list1(nullptr)
    {
    }

    SoundPage::~SoundPage()
    {
    }

    bool SoundPage::run()
    {
        ESP_UTILS_LOGD("SoundPage Run");
        lv_obj_clean(lv_scr_act());

        page_root = settings_ui::create_page(lv_scr_act());

        settings_ui::init_list_styles(style_list, style_list_btn, style_list_text, style_list_btn_pressed);
        list1 = settings_ui::create_content_list(page_root);
        lv_obj_add_style(list1, &style_list, LV_PART_MAIN);

        settings_ui::add_section(list1, tr("Output"), style_list_text);

        settings_ui::add_level(list1, tr("Volume"), CFG_VOLUME, 0, [](int value) { bsp_extra_codec_volume_set(value, nullptr); }, style_list_btn);

        lv_obj_t *done = settings_ui::add_switch_row(list1, tr("Sound at the end"), cfg_done_sound(), style_list_btn, style_list_btn_pressed);
        lv_obj_add_event_cb(done, [](lv_event_t *e) {
            if (!cfg_done_sound_set(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED))) {
                ESP_UTILS_LOGW("Sound at the end not saved");   // holds until the next start
            }
        }, LV_EVENT_VALUE_CHANGED, nullptr);
        settings_ui::add_note(list1, tr("Three notes say when an answer has been read out. With the display off they always do."), style_list_text);
        return true;
    }

    bool SoundPage::back()
    {
        ESP_UTILS_LOGD("SoundPage Back");
        Settings::requestInstance()->showRootPage();
        return true;
    }

    bool SoundPage::close()
    {
        ESP_UTILS_LOGD("SoundPage Close");
        if (page_root != nullptr)
        {
            lv_obj_del(page_root);
            page_root = nullptr;
            list1 = nullptr;
            settings_ui::reset_list_styles(style_list, style_list_btn, style_list_text, style_list_btn_pressed);
        }
        return true;
    }

} // namespace esp_brookesia::apps
