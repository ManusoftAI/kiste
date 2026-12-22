#pragma once

#include "systems/phone/esp_brookesia_phone_app.hpp"
#include "box_ui.h"

namespace esp_brookesia::apps {

/**
 * Quota app: shows vendor and quotas of the language model (e.g. Claude 5 hours / week).
 * The data comes from the server (GET /api/box/usage) and is the same for all vendors, the app knows
 * none of them: it shows name, labels, share and reset just as the server delivers them.
 * Antippen = sofort neu abfragen.
 */
class UsageApp: public systems::phone::App {
public:
    static UsageApp *requestInstance();
    ~UsageApp();

protected:
    UsageApp();

    bool run(void) override;
    bool back(void) override;
    bool close(void) override;
    bool init(void) override;

private:
    static UsageApp *_instance;
    lv_obj_t *_title = nullptr;
    lv_obj_t *_age = nullptr;
    lv_obj_t *_val = nullptr;
    lv_obj_t *_sub = nullptr;
    lv_obj_t *_val2 = nullptr;
    lv_obj_t *_foot = nullptr;
    lv_obj_t *_reset[2] = {nullptr, nullptr};
    ui_ring_t _ring[2] = {};
    lv_timer_t *_timer = nullptr;
    uint32_t _seen_seq = UINT32_MAX;
    uint32_t _last_fetch_ms = 0;

    void rebuild(void);
    void tickFooter(void);
    static void timerCb(lv_timer_t *timer);
    static void tapCb(lv_event_t *e);
    static void fetchTask(void *arg);
};

} // namespace esp_brookesia::apps
