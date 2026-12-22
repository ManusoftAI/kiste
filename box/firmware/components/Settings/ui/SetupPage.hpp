#pragma once

#include "lvgl.h"

namespace esp_brookesia::apps {

// "Setup": shows the QR code for the setup from a phone or computer, the rest happens in box_setup.c
class SetupPage {
public:
    static SetupPage &instance();
    void run();
    void close();

private:
    void refresh();
    lv_obj_t *_root = nullptr, *_qr = nullptr, *_text = nullptr, *_switch = nullptr, *_switch_text = nullptr;
    lv_timer_t *_timer = nullptr;
    char _shown[128] = "";
    bool _own_wifi = true;
    bool _start = false;   // as soon as an earlier setup has ended
};

} // namespace esp_brookesia::apps
