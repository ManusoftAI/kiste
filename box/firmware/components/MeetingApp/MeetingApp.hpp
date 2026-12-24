#pragma once
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {

/** Records a meeting to the microSD. It can only be left when nothing is being recorded. */
class MeetingApp: public systems::phone::App {
public:
    static MeetingApp *requestInstance();
    static void tileStatus(char *out, size_t n);

protected:
    MeetingApp();
    bool init(void) override { return true; }
    bool run(void) override;
    bool back(void) override;
    bool close(void) override;
};

} // namespace esp_brookesia::apps
