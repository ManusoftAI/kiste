#pragma once
#include "box_ui.h"
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {

/** What was before: conversations to read and to go on with, those of the kids mode, and dictations. */
class HistoryApp: public systems::phone::App {
public:
    static HistoryApp *requestInstance();
    static void which(ui_look_t look);   // before it is opened

protected:
    HistoryApp();
    bool init(void) override;
    bool run(void) override;
    bool back(void) override;
    bool close(void) override;
};

} // namespace esp_brookesia::apps
