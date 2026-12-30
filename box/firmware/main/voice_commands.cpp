// Does what was asked for by voice: "start a meeting", "open the settings", "louder". The server understands the sentence and
// names one of these (kiste/commands.py), everything else is ignored. Several come one after the other. A new one needs a higher number for `can` in
// voice_engine.c, so that the server does not promise anything to an older box.
#include "voice_commands.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "Settings.hpp"
#include "box_config.h"
#include "box_power.h"
#include "bsp/esp-bsp.h"
#include "bsp_board_extra.h"
#include "esp_log.h"
#if BOX_HAS_VoiceApp
#include "VoiceApp.hpp"
#include "voice_engine.h"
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

using namespace esp_brookesia;
using namespace esp_brookesia::apps;

static systems::phone::Phone *s_phone;

// Light on for what was asked for. In this order: with the light, the voice app would come and cover it
static void show(void)
{
#if BOX_HAS_VoiceApp
    VoiceApp::stayBack();
#endif
    box_power_wake();
}

static void open(systems::base::App *app)
{
    show();
    systems::base::Context::AppEventData ev = {
        .id = app->getId(), .type = systems::base::Context::AppEventType::START, .data = nullptr,
    };
    s_phone->sendAppEvent(&ev);
}

static int step(int now, int by, int least) { return std::clamp(now + by, least, 100); }

static void look(lv_timer_t *)
{
#if BOX_HAS_VoiceApp
    char what[24];
    if (!ve_take_command(what, sizeof(what))) return;
    auto is = [&what](const char *name) { return strcmp(what, name) == 0; };
    ESP_LOGI("command", "%s", what);
    if (is("volume.up") || is("volume.down")) {
        const int volume = step(cfg_level(CFG_VOLUME), is("volume.up") ? 20 : -20, 20);
        bsp_extra_codec_volume_set(volume, nullptr);
        cfg_level_set(CFG_VOLUME, volume);
    } else if (is("brightness.up") || is("brightness.down")) {
        box_power_wake();   // dimmed, one would not see it
        const int brightness = step(cfg_level(CFG_BRIGHTNESS), is("brightness.up") ? 20 : -20, 20);
        bsp_display_brightness_set(brightness);
        cfg_level_set(CFG_BRIGHTNESS, brightness);
    } else if (is("open.settings")) open(Settings::requestInstance());
    else if (is("open.setup")) {
        Settings::requestSetup();
        open(Settings::requestInstance());
    } else if (is("open.home")) {
        show();
        if (s_phone->getManager().getActiveApp()) s_phone->sendNavigateEvent(systems::base::Manager::NavigateType::HOME);
        else box_power_go_home();   // from a page with tiles
    }
#if BOX_HAS_ServerApp
    else if (strncmp(what, "server.", 7) == 0) {   // the list shows which one it is now, and whether it answers
        open(ServerApp::requestInstance());
        ve_try_server(atoi(what + 7));
    }
#endif
#if BOX_HAS_MeetingApp
    else if (is("meeting.start") || is("open.meetings")) {
        MeetingApp::ask(is("meeting.start"));
        open(MeetingApp::requestInstance());
    }
#endif
#if BOX_HAS_HistoryApp
    else if (is("open.dictations")) {
        HistoryApp::which(UI_DICTATION);
        open(HistoryApp::requestInstance());
    }
#endif
#endif
}

void voice_commands_start(systems::phone::Phone *phone)
{
    s_phone = phone;
    lv_timer_create(look, 200, nullptr);
}
