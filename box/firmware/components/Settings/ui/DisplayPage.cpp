#include <vector>
#include "DisplayPage.hpp"
#include "box_config.h"
#include "box_lang.h"
#include "SettingsUI.hpp"
#include "esp_log.h"
#include "../Settings.hpp"

#define ESP_UTILS_LOG_TAG "BS:DisplayPage"
#include "esp_lib_utils.h"

namespace esp_brookesia::apps
{
    DisplayPage *DisplayPage::_instance = nullptr;

    DisplayPage *DisplayPage::requestInstance(bool use_status_bar, bool use_navigation_bar)
    {
        if (_instance == nullptr)
        {
            _instance = new DisplayPage(use_status_bar, use_navigation_bar);
        }
        return _instance;
    }

    DisplayPage::DisplayPage(bool use_status_bar, bool use_navigation_bar)
        : App("Display", nullptr, true, use_status_bar, use_navigation_bar),
          page_root(nullptr), list1(nullptr)
    {
    }

    DisplayPage::~DisplayPage()
    {
    }

    bool DisplayPage::run()
    {
        ESP_UTILS_LOGD("DisplayPage Run");
        lv_obj_clean(lv_scr_act());

        page_root = settings_ui::create_page(lv_scr_act());

        settings_ui::init_list_styles(style_list, style_list_btn, style_list_text, style_list_btn_pressed);
        list1 = settings_ui::create_content_list(page_root);
        lv_obj_add_style(list1, &style_list, LV_PART_MAIN);

        settings_ui::add_section(list1, tr("Screen"), style_list_text);

        settings_ui::add_level(list1, tr("Brightness"), CFG_BRIGHTNESS, 20, [](int value) { bsp_display_brightness_set(value); }, style_list_btn);

        settings_ui::add_section(list1, tr("Design"), style_list_text);
        const ui_theme_t *design;
        for (int i = 0; (design = ui_theme_at(i)) != nullptr; i++) {
            lv_obj_t *row = settings_ui::add_design_row(list1, design, design == ui_theme(), style_list_btn, style_list_btn_pressed);
            lv_obj_add_event_cb(row, design_cb, LV_EVENT_CLICKED, const_cast<ui_theme_t *>(design));
        }
        return true;
    }

    void DisplayPage::design_cb(lv_event_t *e)
    {
        const auto *design = static_cast<const ui_theme_t *>(lv_event_get_user_data(e));
        if (design == ui_theme()) {
            return;
        }
        if (!cfg_design_set(design->id)) {
            ESP_UTILS_LOGW("Design not saved");   // holds until the next start
        }
        ui_theme_use(design->id);   // the start screen notices by itself
        lv_async_call([](void *) {  // not here: the row that was tapped goes away
            // Apps in the background keep the ground they were drawn with: close them, the next start draws them anew
            if (auto *ctx = Settings::requestInstance()->getSystemContext()) {
                auto &manager = ctx->getManager();
                std::vector<int> ids;
                for (int i = 0; i < manager.getRunningAppCount(); i++) {
                    auto *app = manager.getRunningAppByIdenx(i);
                    if (app != nullptr && app != manager.getActiveApp()) ids.push_back(app->getId());
                }
                for (int id : ids) {
                    systems::base::Context::AppEventData ev = {.id = id, .type = systems::base::Context::AppEventType::STOP, .data = nullptr};
                    ctx->sendAppEvent(&ev);
                }
            }
            if (_instance != nullptr && _instance->page_root != nullptr) {
                const int32_t y = lv_obj_get_scroll_y(_instance->list1);
                _instance->close();
                _instance->run();
                lv_obj_update_layout(_instance->list1);
                lv_obj_scroll_to_y(_instance->list1, y, LV_ANIM_OFF);
            }
        }, nullptr);
    }

    bool DisplayPage::back()
    {
        ESP_UTILS_LOGD("DisplayPage Back");
        Settings::requestInstance()->showRootPage();
        return true;
    }

    bool DisplayPage::close()
    {
        ESP_UTILS_LOGD("DisplayPage Close");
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
