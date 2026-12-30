#pragma once
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {

/** Choose the server the Kiste talks to, and see which ones answer. */
class ServerApp: public systems::phone::App {
public:
    static ServerApp *requestInstance();
    static const char *tileIcon();
    static void tileStatus(char *out, size_t n);   // the one in use, and whether it answers
    static void show(lv_obj_t *screen);   // the list, also as a page of the settings. It exists once: the last one to show it has it
    static void hide();

protected:
    ServerApp();
    bool init(void) override;
    bool run(void) override;
    bool back(void) override;
    bool close(void) override;
    bool resume(void) override;

private:
    static void refresh(bool force);
};

} // namespace esp_brookesia::apps
