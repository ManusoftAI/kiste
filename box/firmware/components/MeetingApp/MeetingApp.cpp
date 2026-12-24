#include "MeetingApp.hpp"

#include <cstdio>
#include "box_battery.h"
#include "box_lang.h"
#include "box_power.h"
#include "meeting.h"
#include "meeting_upload.h"
#include "meeting_view.h"
#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "MeetingApp"
#include "esp_lib_utils.h"

LV_IMG_DECLARE(img_app_voice);

namespace esp_brookesia::apps {

#define DARK_PERCENT 50   // almost everything is black: must be readable from across the table and hardly costs battery

static lv_timer_t *s_timer;

static const char *note_text(const meet_status_t &st)
{
    if (st.state == MEET_RECORDING) return tr("Hold for 2 seconds to stop");
    if (st.state == MEET_SAVING) return tr("Saving …");
    if (st.state == MEET_STARTING) return "";
    switch (st.note) {
    case MEET_BUSY: return tr("The Kiste is still busy with a question. Try again in a moment.");
    case MEET_UPDATE: return tr("An update or the setup is running. Try again afterwards.");
    case MEET_BATTERY: return st.seconds ? tr("Ended because the battery is almost empty. The recording is saved.")
                                         : tr("The battery is almost empty. Plug in the cable first.");
    case MEET_NO_CARD: return tr("No microSD card. The recording needs one.");
    case MEET_FULL: return tr("The microSD card is full.");
    case MEET_CARD: return st.seconds ? tr("Ended because the microSD card failed. What came before is saved.")
                                      : tr("The microSD card cannot be written.");
    case MEET_AUDIO: return tr("The microphone does not work right now.");
    default: break;
    }
    if (!st.seconds) return tr("Records until you stop it, also without Wi-Fi");
    switch (meeting_upload_state()) {
    case MEET_SENDING: return tr("On its way to the server …");
    case MEET_WAITING: return tr("It is on the microSD card and goes to the server when there is Wi-Fi.");
    default: return tr("It is on the server.");
    }
}

static void refresh(lv_timer_t *)
{
    meet_status_t st;
    meeting_get(&st);
    static int pct = -1, n;
    if (n++ % 50 == 0) {   // the battery every 5 s
        int mv;
        bool charging;
        if (!box_battery_get(&pct, &mv, &charging)) pct = -1;
    }
    meeting_view_t v = {};
    v.recording = st.state == MEET_RECORDING;
    v.working = st.state == MEET_STARTING || st.state == MEET_SAVING;
    v.saved = st.state == MEET_IDLE && st.note == MEET_OK && st.seconds;
    v.dark = box_power_screen() == BOX_SCREEN_DIM;
    static bool was_dark;
    const bool dark = v.dark && v.recording;
    if (dark && !was_dark) box_power_dim_level(DARK_PERCENT);
    was_dark = dark;
    v.seconds = st.seconds;
    v.level = st.level;
    v.battery = pct;
    v.note = note_text(st);
    v.bad = st.state == MEET_IDLE && st.note != MEET_OK;
    meeting_view_set(&v);
}

MeetingApp *MeetingApp::requestInstance()
{
    static MeetingApp *instance = new MeetingApp();
    return instance;
}

bool MeetingApp::init(void) { return meeting_upload_start(); }

MeetingApp::MeetingApp() : App(tr("Meeting"), &img_app_voice, true, false, false) {}

void MeetingApp::tileStatus(char *out, size_t n)
{
    snprintf(out, n, "%s", tr("Record a conversation"));
}

bool MeetingApp::run(void)
{
    close();
    meeting_view_create(lv_screen_active(), [] { meeting_start(); }, meeting_stop);
    s_timer = lv_timer_create(refresh, 100, nullptr);
    refresh(nullptr);
    return s_timer != nullptr;
}

bool MeetingApp::back(void)
{
    meet_status_t st;
    meeting_get(&st);
    if (st.state != MEET_IDLE) return true;   // nobody would see that it goes on
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool MeetingApp::close(void)
{
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = nullptr;
    return true;
}

} // namespace esp_brookesia::apps
