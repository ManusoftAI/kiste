/*
 * SPDX-FileCopyrightText: 2023-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <ctime>
#include <cstring>
#include <dirent.h>
#include "box_lang.h"
#include <iterator>
#include <atomic>
#include <new>

#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "esp_brookesia.hpp"
#include "square_theme.hpp"
#include "touch_feed.h"
#include "usb_storage.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "box_config.h"
#include "box_ui.h"
#include "box_service.h"
#include "box_setup.h"
#include "esp_lv_adapter.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#if BOX_HAS_Settings
#include "Settings.hpp"
#endif
#if BOX_HAS_VoiceApp
#include "VoiceApp.hpp"
#endif
#if BOX_HAS_UsageApp
#include "UsageApp.hpp"
#endif
#if BOX_HAS_ServerApp
#include "ServerApp.hpp"
#endif
#if BOX_HAS_MeetingApp
#include "MeetingApp.hpp"
#endif
#if BOX_HAS_HistoryApp
#include "HistoryApp.hpp"
#endif
#include "bsp_board_extra.h"
#include "rtc_service.h"
#include "storage_service.h"
#include "system_status.hpp"
#include "box_power.h"
#include "voice_commands.h"
#if BOX_HAS_UsageApp
#include "StartScreen.hpp"
#endif
#include "ui_diagnostics.hpp"

#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "BrookesiaFirmware"
#include "esp_lib_utils.h"

LV_IMAGE_DECLARE(img_boot_kiste);

using namespace esp_brookesia;
using namespace esp_brookesia::gui;
using namespace esp_brookesia::systems::phone;

namespace {

constexpr uint32_t BROOKESIA_LVGL_TASK_STACK_SIZE = 16 * 1024;
// A full-width RGB565 stripe must fit in a single DMA transaction. The
// LCD bus limit is set in display_qspi_tuning.yaml. Narrow regions can
// span more rows but LVGL never exceeds this byte capacity.
constexpr uint16_t BROOKESIA_LCD_DRAW_BUFFER_HEIGHT = 4;
static_assert(BSP_LCD_H_RES * BROOKESIA_LCD_DRAW_BUFFER_HEIGHT * sizeof(uint16_t) <= 4092);

class BootLoadingUi {
public:
    static constexpr uint32_t STATUS_UPDATE_PERIOD_MS = 30;
    static constexpr uint32_t READY_HOLD_MS = 300;
    static constexpr uint32_t FADE_OUT_TIME_MS = 240;

    bool create()
    {
        root_ = lv_obj_create(lv_layer_top());
        if (root_ == nullptr) {
            return false;
        }

        image_ = lv_image_create(root_);
        dot_ = lv_obj_create(root_);
        status_ = lv_label_create(root_);
        progress_ = lv_bar_create(root_);
        if (image_ == nullptr || dot_ == nullptr ||
                status_ == nullptr || progress_ == nullptr) {
            destroy();
            return false;
        }

        // Keep the loading composition centred within the 480 x 480 AMOLED.
        lv_obj_remove_style_all(root_);
        lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
        lv_obj_align(root_, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_bg_color(root_, lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_add_flag(root_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(
            root_,
            LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE
        );

        // Kiste: name and bar instead of a spinner and steps in between (those are in the log)
        lv_image_set_src(image_, &img_boot_kiste);
        lv_obj_set_style_image_recolor(image_, lv_color_hex(ui_theme()->logo), LV_PART_MAIN);   // only a shape (A8)
        lv_obj_set_style_image_recolor_opa(image_, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_align(image_, LV_ALIGN_CENTER, 0, -30);

        // dot of the i (i at x=80, centre 100 above the baseline, see make_assets.py), breathes during the start
        lv_obj_remove_style_all(dot_);
        lv_obj_set_size(dot_, 24, 24);
        lv_obj_set_style_radius(dot_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_bg_color(dot_, lv_color_hex(0xFF5A36), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(dot_, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_align_to(dot_, image_, LV_ALIGN_TOP_LEFT, 14 + 80 - 12, 124 - 100 - 12);
        lv_anim_t breathe;
        lv_anim_init(&breathe);
        lv_anim_set_var(&breathe, dot_);
        lv_anim_set_values(&breathe, LV_OPA_COVER, LV_OPA_50);
        lv_anim_set_duration(&breathe, 1100);
        lv_anim_set_reverse_duration(&breathe, 1100);
        lv_anim_set_path_cb(&breathe, lv_anim_path_ease_in_out);
        lv_anim_set_repeat_count(&breathe, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_exec_cb(&breathe, [](void *object, int32_t opacity) {
            lv_obj_set_style_bg_opa(static_cast<lv_obj_t *>(object), opacity, LV_PART_MAIN);
        });
        lv_anim_start(&breathe);

        // only visible in case of an error
        lv_obj_set_width(status_, lv_pct(84));
        lv_obj_set_style_text_align(status_, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_style_text_font(status_, &lv_font_montserrat_20, LV_PART_MAIN);
        lv_obj_set_style_text_color(status_, lv_color_hex(0xF7F9FA), LV_PART_MAIN);
        lv_obj_align(status_, LV_ALIGN_CENTER, 0, 170);
        lv_label_set_text(status_, "");

        lv_obj_set_size(progress_, lv_pct(40), 4);
        lv_obj_align(progress_, LV_ALIGN_CENTER, 0, 120);
        lv_bar_set_range(progress_, 0, 100);
        lv_obj_set_style_radius(progress_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_radius(progress_, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(progress_, lv_color_hex(0x2A343B), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(progress_, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(progress_, lv_color_hex(0xFF5A36), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(progress_, LV_OPA_COVER, LV_PART_INDICATOR);

        update_timer_ = lv_timer_create(onUpdateTimer, STATUS_UPDATE_PERIOD_MS, this);
        if (update_timer_ == nullptr) {
            destroy();
            return false;
        }

        setStageNow(8);
        lv_obj_invalidate(root_);
        return true;
    }

    void useDesign()   // the settings are only readable after the first picture is there
    {
        if (root_ == nullptr) {
            return;
        }
        lv_obj_set_style_image_recolor(image_, lv_color_hex(ui_theme()->logo), LV_PART_MAIN);
        lv_obj_set_style_bg_color(dot_, lv_color_hex(UI_ACCENT), LV_PART_MAIN);
        lv_obj_set_style_radius(dot_, ui_radius(LV_RADIUS_CIRCLE), LV_PART_MAIN);
        lv_obj_set_style_bg_color(progress_, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    }

    void queueStage(const char *status, int progress)
    {
        if (status == nullptr || root_ == nullptr) {
            return;
        }

        if (progress < 0) {
            progress = 0;
        } else if (progress > 100) {
            progress = 100;
        }

        // Status strings passed during startup are string literals.  Atomics
        // let app_main publish progress without touching LVGL from its task;
        // the LVGL timer applies the pending state under the adapter's owner.
        pending_status_.store(status, std::memory_order_relaxed);
        pending_progress_.store(progress, std::memory_order_relaxed);
        pending_revision_.fetch_add(1, std::memory_order_release);
    }

    void showError(const char *status)
    {
        if (root_ == nullptr) {
            return;
        }

        stopUpdateTimer();
        lv_label_set_text(status_, status);
        lv_bar_set_value(progress_, 100, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(progress_, lv_color_hex(0xF06A6A), LV_PART_INDICATOR);
        lv_obj_move_foreground(root_);
        lv_obj_invalidate(root_);
    }

    void finish()
    {
        if (root_ == nullptr) {
            return;
        }

        stopUpdateTimer();
        setStageNow(100);

        lv_anim_t fade;
        lv_anim_init(&fade);
        lv_anim_set_var(&fade, root_);
        lv_anim_set_values(&fade, LV_OPA_COVER, LV_OPA_TRANSP);
        lv_anim_set_time(&fade, FADE_OUT_TIME_MS);
        lv_anim_set_delay(&fade, READY_HOLD_MS);
        lv_anim_set_exec_cb(&fade, [](void *object, int32_t opacity) {
            lv_obj_set_style_opa(static_cast<lv_obj_t *>(object), opacity, LV_PART_MAIN);
        });
        lv_anim_set_completed_cb(&fade, lv_obj_delete_anim_completed_cb);
        lv_anim_start(&fade);

        // LVGL owns and deletes the root when the fade completes.
        clearObjectPointers();
    }

    void attachToTopLayer(lv_display_t *display)
    {
        attachToLayer(display != nullptr ? lv_display_get_layer_top(display) : nullptr);
    }

    void attachToSystemLayer(lv_display_t *display)
    {
        attachToLayer(display != nullptr ? lv_display_get_layer_sys(display) : nullptr);
    }

    void destroy()
    {
        stopUpdateTimer();
        if (root_ != nullptr) {
            lv_obj_delete(root_);
        }
        clearObjectPointers();
    }

private:
    static void onUpdateTimer(lv_timer_t *timer)
    {
        auto *self = static_cast<BootLoadingUi *>(lv_timer_get_user_data(timer));
        if (self != nullptr) {
            self->applyPendingStage();
        }
    }

    void applyPendingStage()
    {
        const uint32_t revision = pending_revision_.load(std::memory_order_acquire);
        if (revision == applied_revision_) {
            return;
        }

        const char *status = pending_status_.load(std::memory_order_relaxed);
        const int progress = pending_progress_.load(std::memory_order_relaxed);
        if (status != nullptr) {
            setStageNow(progress);
        }
        applied_revision_ = revision;
    }

    void setStageNow(int progress)
    {
        if (root_ == nullptr) {
            return;
        }
        lv_bar_set_value(progress_, progress, LV_ANIM_OFF);
        lv_obj_move_foreground(root_);
    }

    void stopUpdateTimer()
    {
        if (update_timer_ != nullptr) {
            lv_timer_delete(update_timer_);
            update_timer_ = nullptr;
        }
    }

    void clearObjectPointers()
    {
        root_ = nullptr;
        image_ = nullptr;
        dot_ = nullptr;
        status_ = nullptr;
        progress_ = nullptr;
    }

    void attachToLayer(lv_obj_t *parent)
    {
        if (root_ == nullptr || parent == nullptr) {
            return;
        }
        if (lv_obj_get_parent(root_) != parent) {
            lv_obj_set_parent(root_, parent);
            lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
            lv_obj_align(root_, LV_ALIGN_CENTER, 0, 0);
        }
        lv_obj_move_foreground(root_);
    }

    lv_obj_t *root_ = nullptr;
    lv_obj_t *image_ = nullptr;
    lv_obj_t *dot_ = nullptr;
    lv_obj_t *status_ = nullptr;
    lv_obj_t *progress_ = nullptr;
    lv_timer_t *update_timer_ = nullptr;
    std::atomic<const char *> pending_status_{nullptr};
    std::atomic<int> pending_progress_{0};
    std::atomic<uint32_t> pending_revision_{0};
    uint32_t applied_revision_ = 0;
};

void refresh_boot_loading(BootLoadingUi &loading, const char *status, int progress)
{
    ESP_UTILS_LOGI("Startup stage: %s (%d%%)", status, progress);
    loading.queueStage(status, progress);
}

class BootLoadingFailureGuard {
public:
    BootLoadingFailureGuard(BootLoadingUi &loading, lv_display_t *display)
        : _loading(loading), _display(display) {}

    ~BootLoadingFailureGuard()
    {
        if (!_armed) {
            return;
        }
        LvLockGuard gui_guard;
        _loading.attachToSystemLayer(_display);
        _loading.showError("Start failed.\nPlease switch it off and on again.");
    }

    BootLoadingFailureGuard(const BootLoadingFailureGuard &) = delete;
    BootLoadingFailureGuard &operator=(const BootLoadingFailureGuard &) = delete;

    void dismiss() { _armed = false; }

private:
    BootLoadingUi &_loading;
    lv_display_t *_display;
    bool _armed = true;
};

void set_display_inputs_enabled_locked(lv_display_t *display, bool enabled)
{
    for (lv_indev_t *indev = lv_indev_get_next(nullptr); indev != nullptr;
            indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_display(indev) == display) {
            lv_indev_enable(indev, enabled);
        }
    }
}

class DisplayInputGuard {
public:
    explicit DisplayInputGuard(lv_display_t *display) : _display(display), _active(false)
    {
        if (_display != nullptr && esp_lv_adapter_lock(-1) == ESP_OK) {
            set_display_inputs_enabled_locked(_display, false);
            esp_lv_adapter_unlock();
            _active = true;
        }
    }

    ~DisplayInputGuard() { enable(); }

    DisplayInputGuard(const DisplayInputGuard &) = delete;
    DisplayInputGuard &operator=(const DisplayInputGuard &) = delete;

    void enable()
    {
        if (_active && esp_lv_adapter_lock(-1) == ESP_OK) {
            set_display_inputs_enabled_locked(_display, true);
            esp_lv_adapter_unlock();
            _active = false;
        }
    }

private:
    lv_display_t *_display;
    bool _active;
};

void co5300_flush_area(lv_event_t *event)
{
    auto *area = static_cast<lv_area_t *>(lv_event_get_param(event));
    if (area == nullptr) {
        return;
    }

    // CO5300 QSPI transfers must start and end on an even pixel boundary.
    area->x1 = (area->x1 >> 1) << 1;
    area->y1 = (area->y1 >> 1) << 1;
    area->x2 = ((area->x2 >> 1) << 1) + 1;
    area->y2 = ((area->y2 >> 1) << 1) + 1;
}

lv_display_t *start_brookesia_display()
{
    esp_lv_adapter_config_t adapter_config = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_config.task_stack_size = BROOKESIA_LVGL_TASK_STACK_SIZE;
    // Keep UI callbacks off the core feeding the I2S peripherals.
    adapter_config.task_core_id = 1;
    adapter_config.task_priority = 5;
    /* Brookesia runs application entry points directly from LVGL event
     * callbacks. Some applications access SPIFFS/NVS there; ESP-IDF briefly
     * disables the flash/PSRAM cache for those operations, so the executing
     * task's stack must remain in internal RAM. An external LVGL stack trips
     * esp_task_stack_is_sane_cache_disabled(). */
    adapter_config.stack_in_psram = false;
    if (esp_lv_adapter_init(&adapter_config) != ESP_OK) {
        return nullptr;
    }

    // Reserve both transfer buffers before audio and Wi-Fi start. DMA reads
    // internal SRAM directly, without allocating bounce buffers per flush.
    esp_lcd_panel_handle_t panel = nullptr;
    esp_lcd_panel_io_handle_t panel_io = nullptr;
    if (bsp_display_get_handles(&panel, &panel_io) != ESP_OK) {
        return nullptr;
    }

    esp_lv_adapter_display_config_t display_config =
        ESP_LV_ADAPTER_DISPLAY_SPI_WITHOUT_PSRAM_DEFAULT_CONFIG(
            panel,
            panel_io,
            BSP_LCD_H_RES,
            BSP_LCD_V_RES,
            ESP_LV_ADAPTER_ROTATE_0
        );
    display_config.profile.buffer_height = BROOKESIA_LCD_DRAW_BUFFER_HEIGHT;
    display_config.profile.require_double_buffer = true;
    lv_display_t *display = esp_lv_adapter_register_display(&display_config);
    if (display == nullptr) {
        return nullptr;
    }
    lv_display_add_event_cb(display, co5300_flush_area, LV_EVENT_INVALIDATE_AREA, nullptr);

    esp_lcd_touch_handle_t touch = nullptr;
    if (bsp_touch_get_handle(&touch) != ESP_OK) {
        touch = nullptr;   // Kiste: a picture, both keys and the next update are worth more than no start at all
    }
    if (touch_feed_register(display, touch) == nullptr) {
        return nullptr;
    }

    // Match the P4 reference startup sequence: keep the panel dark until the
    // first complete loading frame is ready, avoiding a flash of an empty LVGL
    // screen between panel initialization and UI creation.
    if (bsp_display_backlight_off() != ESP_OK || esp_lv_adapter_start() != ESP_OK) {
        return nullptr;
    }
    return display;
}

esp_err_t init_nvs()
{
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), ESP_UTILS_LOG_TAG, "Erase NVS failed");
        result = nvs_flash_init();
    }
    return result;
}

void update_desktop_status(lv_timer_t *timer)
{
    auto *phone = static_cast<Phone *>(lv_timer_get_user_data(timer));
    if (phone == nullptr) {
        return;
    }

    time_t now = 0;
    struct tm time_info = {};
    time(&now);
    localtime_r(&now, &time_info);

    if (auto *status_bar = phone->getDisplay().getStatusBar()) {
        status_bar->setClock(time_info.tm_hour, time_info.tm_min);
    }
    if (auto *recents = phone->getDisplay().getRecentsScreen()) {
        constexpr auto internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
        recents->setMemoryLabel(
            heap_caps_get_free_size(internal) / 1024, heap_caps_get_total_size(internal) / 1024,
            heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024, heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024
        );
    }
}

}  // namespace

// Kiste: progress of an update on top of everything (bar + percent) while it is loading
static void ota_overlay_cb(lv_timer_t *)
{
    static lv_obj_t *overlay, *title, *bar, *pct;
    box_ota_progress_t p;
    box_ota_get_progress(&p);
    if (!p.active) {
        if (overlay) {
            lv_obj_delete(overlay);
            overlay = nullptr;
        }
        return;
    }
    if (!overlay) {
        overlay = lv_obj_create(lv_layer_sys());   // top layer: boot picture/status bar cannot cover it
        lv_obj_remove_style_all(overlay);
        lv_obj_set_size(overlay, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(overlay, LV_OPA_90, 0);
        lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE);   // catch touches
        title = lv_label_create(overlay);
        lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_obj_align(title, LV_ALIGN_CENTER, 0, -60);
        bar = lv_bar_create(overlay);
        lv_obj_set_size(bar, 320, 18);
        lv_obj_align(bar, LV_ALIGN_CENTER, 0, 0);
        lv_bar_set_range(bar, 0, 100);
        lv_obj_set_style_bg_color(bar, lv_color_hex(UI_OFF), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
        lv_obj_set_style_radius(bar, 9, LV_PART_MAIN);
        lv_obj_set_style_radius(bar, 9, LV_PART_INDICATOR);
        pct = lv_label_create(overlay);
        lv_obj_set_style_text_font(pct, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(pct, lv_color_hex(0x8E8E93), 0);
        lv_obj_align(pct, LV_ALIGN_CENTER, 0, 44);
    }
    lv_obj_t *top = lv_obj_get_parent(overlay);
    if (lv_obj_get_index(overlay) != (int32_t)lv_obj_get_child_count(top) - 1) {
        lv_obj_move_foreground(overlay);   // otherwise other layers (boot picture) slip in front
    }
    lv_label_set_text(title, p.restarting ? tr("Restarting ...") : tr("Loading the update"));
    lv_bar_set_value(bar, p.percent, LV_ANIM_ON);
    lv_label_set_text_fmt(pct, "%d %%", p.percent);
}

// Designs from the microSD: kiste/designs/*.json, see docs/designs.md. Only at the start: a design in use has to stay
static void load_designs(void)
{
    static constexpr size_t MAX_SIZE = 8 * 1024;
    DIR *dir = opendir(STORAGE_SERVICE_MOUNT_POINT "/kiste/designs");
    if (dir == nullptr) {
        return;
    }
    char *text = static_cast<char *>(heap_caps_malloc(MAX_SIZE, MALLOC_CAP_SPIRAM));
    while (const dirent *entry = text ? readdir(dir) : nullptr) {
        const size_t len = strlen(entry->d_name);
        if (entry->d_name[0] == '.' || len < 6 || strcasecmp(entry->d_name + len - 5, ".json") != 0) {   // "._x.json" is from macOS
            continue;
        }
        char path[320];
        snprintf(path, sizeof(path), STORAGE_SERVICE_MOUNT_POINT "/kiste/designs/%s", entry->d_name);
        const char *wrong = "cannot be read";
        if (FILE *f = fopen(path, "rb")) {
            const size_t n = fread(text, 1, MAX_SIZE, f);
            fclose(f);
            text[n < MAX_SIZE ? n : MAX_SIZE - 1] = 0;
            wrong = n == MAX_SIZE ? "larger than 8 KB" : ui_theme_add(text);
        }
        if (wrong != nullptr) {
            ESP_LOGW("design", "%s: %s", entry->d_name, wrong);
        } else {
            ESP_LOGI("design", "%s loaded", entry->d_name);
        }
    }
    heap_caps_free(text);
    closedir(dir);
}

extern "C" void app_main(void)
{
    box_log_capture_start();   // Kiste: write the log from the beginning (GET /log)
    box_power_release_sleep_holds();   // before display/touch/audio: release the pins held in deep sleep
#if BOX_HAS_VoiceApp
    if (box_power_starts_dark()) {
        // Wi-Fi before the audio: with the microphone first, signing in failed in 10 of 63 starts, without recording in none
        // of 67. The recording begins a few tenths of a second later, the network is there some seconds sooner.
        const int64_t t0 = esp_timer_get_time();
        const esp_err_t wifi = nvs_flash_init() == ESP_OK ? brookesia::system_status::start_wifi_first() : ESP_FAIL;
        ESP_LOGI("kiste", "Wi-Fi first: %s, %d ms, internal memory %u, largest piece %u", esp_err_to_name(wifi),
                 (int)((esp_timer_get_time() - t0) / 1000), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        if (wifi == ESP_OK || init_nvs() == ESP_OK) bsp_extra_codec_volume_set(cfg_level(CFG_VOLUME), nullptr);   // before the first sound
        esp_brookesia::apps::VoiceApp::earlyStart();   // side key out of deep sleep: record while the display is still starting
    }
#endif
    ESP_UTILS_LOGI("Starting ESP32-S3-Touch-AMOLED-2.16 Brookesia firmware");
    lv_display_t *display = start_brookesia_display();
    ESP_UTILS_CHECK_NULL_EXIT(display, "Start display failed");

    if (usb_storage_boot()) {
        return;
    }

    LvLock::registerCallbacks([](int timeout_ms) {
        // Keep the signed timeout intact: esp_lv_adapter_lock() treats every
        // negative value (Brookesia uses -1) as an infinite wait.
        return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
    }, []() {
        esp_lv_adapter_unlock();
        return true;
    });

    // Do not allow touches to reach the partially constructed Brookesia tree.
    // The loading root is also clickable, so it continues shielding the home
    // screen during the short Ready hold and fade after input is re-enabled.
    DisplayInputGuard input_guard(display);
    BootLoadingUi boot_loading;
    bool boot_loading_created = false;
    {
        LvLockGuard gui_guard;
        boot_loading_created = boot_loading.create();
        if (boot_loading_created) {
            lv_refr_now(display);
        }
    }
    if (!boot_loading_created) {
        ESP_UTILS_LOGW("Boot loading UI is unavailable");
    } else {
        ESP_UTILS_LOGI("Boot loading UI started");
    }

    // Give the SPI display one complete frame before revealing the AMOLED.
    vTaskDelay(pdMS_TO_TICKS(50));
    // Kiste: woken from deep sleep by the side key or the alarm -> stay dark
    // As bright as the user has set it, from the first picture on. Without NVS it says so below, but one has to see that
    const bool settings = init_nvs() == ESP_OK;
    const esp_err_t backlight_result = box_power_starts_dark() ? bsp_display_backlight_off()
                                       : settings ? bsp_display_brightness_set(cfg_level(CFG_BRIGHTNESS)) : bsp_display_backlight_on();
    if (backlight_result != ESP_OK) {
        ESP_UTILS_LOGW("Turn display on failed: %s", esp_err_to_name(backlight_result));
    }

    BootLoadingFailureGuard boot_failure_guard(boot_loading, display);

    refresh_boot_loading(boot_loading, "Initializing settings...", 14);
    ESP_UTILS_CHECK_ERROR_EXIT(init_nvs(), "Initialize NVS failed");

    refresh_boot_loading(boot_loading, "Synchronizing RTC...", 18);
    setenv("TZ", cfg_tz(), 1);   // Kiste: as the server has told, see box_service.c
    tzset();
    const esp_err_t rtc_result = rtc_service_init();
    if (rtc_result != ESP_OK) {
        ESP_UTILS_LOGW(
            "PCF85063A time synchronization skipped: %s", esp_err_to_name(rtc_result)
        );
    }

    refresh_boot_loading(boot_loading, "Mounting SD card...", 22);
    ESP_UTILS_CHECK_ERROR_EXIT(storage_service_init(), "Initialize SD storage service failed");

    load_designs();
    {
        LvLockGuard gui_guard;
        ui_theme_use(cfg_design());
        boot_loading.useDesign();
    }

    refresh_boot_loading(boot_loading, "Mounting internal storage...", 34);
    const esp_err_t storage_result = bsp_spiffs_mount();
    if (storage_result != ESP_OK && storage_result != ESP_ERR_INVALID_STATE) {
        ESP_UTILS_LOGW("SPIFFS mount skipped: %s", esp_err_to_name(storage_result));
    }

    // Settings exposes the target-board volume control.  Keep the shell usable
    // if an audio peripheral is unavailable during early hardware bring-up.
    refresh_boot_loading(boot_loading, "Starting audio...", 42);
    bsp_extra_codec_volume_set(cfg_level(CFG_VOLUME), nullptr);
    const esp_err_t audio_result = bsp_extra_codec_init();
    if (audio_result != ESP_OK) {
        ESP_UTILS_LOGW("Audio initialization skipped: %s", esp_err_to_name(audio_result));
    }

    refresh_boot_loading(boot_loading, "Building home screen...", 52);
    Phone *phone = new (std::nothrow) Phone();
    ESP_UTILS_CHECK_NULL_EXIT(phone, "Create phone failed");
    StatusBar *status_bar = nullptr;

    {
        // Keep begin() atomic, then reparent the loading root because
        // Phone::begin() replaces LVGL's system layer.
        LvLockGuard gui_guard;
        static_assert(BSP_LCD_H_RES == 480 && BSP_LCD_V_RES == 480);
        static constexpr auto stylesheet = factory::square_theme();
        ESP_UTILS_CHECK_FALSE_EXIT(
            phone->addStylesheet(stylesheet),
            "Add 480x480 phone theme failed"
        );
        ESP_UTILS_CHECK_FALSE_EXIT(phone->begin(), "Begin phone failed");
        boot_loading.attachToSystemLayer(display);
    }

    using namespace esp_brookesia::apps;
    // Kiste: box_apps.cmake says which apps are built (BOX_HAS_<App>).
    struct Shortcut {
        const char *name;
        systems::base::App *(*create)();
    };
    static constexpr Shortcut shortcuts[] = {
#if BOX_HAS_VoiceApp
        {"Voice", []() -> systems::base::App * { return VoiceApp::requestInstance(); }},
#endif
#if BOX_HAS_UsageApp
        {"Quota", []() -> systems::base::App * { return UsageApp::requestInstance(); }},
#endif
#if BOX_HAS_ServerApp
        {"Server", []() -> systems::base::App * { return ServerApp::requestInstance(); }},
#endif
#if BOX_HAS_MeetingApp
        {"Meeting", []() -> systems::base::App * { return MeetingApp::requestInstance(); }},
#endif
#if BOX_HAS_HistoryApp
        {"Conversations", []() -> systems::base::App * { return HistoryApp::requestInstance(); }},
#endif
#if BOX_HAS_Settings
        {"Settings", []() -> systems::base::App * { return Settings::requestInstance(); }},
#endif
    };
    for (size_t i = 0; i < std::size(shortcuts); ++i) {
        const auto &shortcut = shortcuts[i];
        refresh_boot_loading(boot_loading, shortcut.name, 60 + i * 35 / std::size(shortcuts));
        LvLockGuard gui_guard;
        auto *app = shortcut.create();
        if (!app || phone->getManager().installApp(app) < systems::base::App::APP_ID_MIN) {
            ESP_UTILS_LOGE("Could not install %s", shortcut.name);
        }
        boot_loading.attachToSystemLayer(display);
    }

#if BOX_HAS_UsageApp && BOX_HAS_VoiceApp && BOX_HAS_Settings
    {
        // Kiste: start screen and pages with tiles above the icon grid. New apps: add a tile here
        LvLockGuard gui_guard;
#if BOX_HAS_ServerApp
        start_screen_add_tile(LV_SYMBOL_HOME, "Server", ServerApp::requestInstance(), ServerApp::tileStatus, ServerApp::tileIcon);
        Settings::setServerPage(ServerApp::show, ServerApp::hide);
#endif
#if BOX_HAS_MeetingApp
        start_screen_set_meeting(MeetingApp::requestInstance(), MeetingApp::ask);
#endif
#if BOX_HAS_HistoryApp
        start_screen_set_lists(HistoryApp::requestInstance(), HistoryApp::which);
#endif
        start_screen_begin(phone, VoiceApp::requestInstance(), UsageApp::requestInstance(),
                           Settings::requestInstance());
        if (box_setup_requested() || cfg_empty()) {   // just put on over USB, or fresh from the factory
            Settings::requestSetup();
            start_screen_open(Settings::requestInstance());
        }
    }
#endif
    refresh_boot_loading(boot_loading, "Starting status services...", 96);
    {
        LvLockGuard gui_guard;
        auto *status_timer = lv_timer_create(update_desktop_status, 1000, phone);
        ESP_UTILS_CHECK_NULL_EXIT(status_timer, "Create desktop timer failed");
        update_desktop_status(status_timer);
        status_bar = phone->getDisplay().getStatusBar();

        // The adapter starts before Brookesia builds its object tree.  Invalidate
        // the completed screen once so the first frame is not dependent on the
        // collection of small dirty regions produced during app installation.
        lv_obj_invalidate(lv_display_get_screen_active(display));
        boot_loading.attachToSystemLayer(display);
    }

    // Start the monitor only after releasing the initialization lock.  Its
    // worker updates LVGL immediately and would otherwise time out waiting for
    // the main task's still-held recursive lock during the first sample.
    const esp_err_t status_result = brookesia::system_status::start(status_bar, 1000);
    if (status_result != ESP_OK) {
        ESP_UTILS_LOGW(
            "Battery/Wi-Fi status monitor unavailable: %s", esp_err_to_name(status_result)
        );
    }

    {
        LvLockGuard gui_guard;
        boot_loading.attachToSystemLayer(display);
        boot_loading.finish();
    }
    boot_failure_guard.dismiss();
    ESP_UTILS_CHECK_ERROR_EXIT(
        esp_lv_adapter_refresh_now(display), "Refresh initial Brookesia frame failed"
    );

    // Wi-Fi callbacks and the status bar service are now initialized, so user
    // interaction can safely enter Settings or launch an application.
    input_guard.enable();
    ESP_UTILS_LOGI("Brookesia firmware is ready");
    box_service_start();       // Kiste: updates over Wi-Fi, web server /info /log /ota
    {
        LvLockGuard gui_guard;
        lv_timer_create(ota_overlay_cb, 300, nullptr);
    }
    box_power_start();         // dim the display/switch it off, PWR key, deep sleep (before the key: releases GPIO18 from the RTC)
#if BOX_HAS_VoiceApp
    VoiceApp::startButton();   // the side key (GPIO18) opens the voice app
#endif
#if BOX_HAS_MeetingApp
    {
        LvLockGuard gui_guard;
        MeetingApp::ready();
    }
#endif
#if BOX_HAS_VoiceApp
    {
        LvLockGuard gui_guard;
        voice_commands_start(phone);
    }
#endif
    ESP_UTILS_CHECK_ERROR_EXIT(
        ui_diagnostics_start(phone, display), "Start UI diagnostics failed"
    );
}
