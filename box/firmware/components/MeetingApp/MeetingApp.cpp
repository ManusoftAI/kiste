#include "MeetingApp.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include "box_battery.h"
#include "box_ui.h"
#include "box_lang.h"
#include "box_power.h"
#include "esp_heap_caps.h"
#include "meeting.h"
#include "meeting_list_view.h"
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
static bool s_list;             // the list is shown, not the recording
static unsigned s_have;         // version of the list on the display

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

static void row(meeting_row_t *r, const ml_item_t &m)
{
    const time_t t = (time_t)m.t;
    struct tm tm;
    localtime_r(&t, &tm);
    if (m.t) {
        char day[24];
        snprintf(day, sizeof(day), tr("%s, %d %s"), tr_day(tm.tm_wday), tm.tm_mday, tr_month(tm.tm_mon));
        snprintf(r->when, sizeof(r->when), "%s  %d:%02d", day, tm.tm_hour, tm.tm_min);
    } else {
        snprintf(r->when, sizeof(r->when), "%s", tr("Without a date"));
    }
    if (m.seconds) meeting_time(r->length, sizeof(r->length), (uint32_t)m.seconds);
    static const struct { const char *text, *symbol; } STATES[] = {
        {N_("On the microSD card"), LV_SYMBOL_SD_CARD},      {N_("On its way to the server …"), LV_SYMBOL_UPLOAD},
        {N_("Waits to be written down"), LV_SYMBOL_REFRESH}, {N_("Is being written down …"), LV_SYMBOL_EDIT},
        {N_("Could not be written down"), LV_SYMBOL_WARNING}, {N_("Nobody spoke"), LV_SYMBOL_MUTE},
        {N_("Speakers open"), LV_SYMBOL_OK},   {N_("Written down"), LV_SYMBOL_OK},
    };
    const char *state = tr(STATES[m.state].text);
    if (m.state != ML_NAMES || m.days < 0 || m.days > 3) snprintf(r->state, sizeof(r->state), "%s", state);
    else if (m.days < 2) snprintf(r->state, sizeof(r->state), tr("%s, sound only today"), state);
    else snprintf(r->state, sizeof(r->state), tr("%s, sound for %d days"), state, m.days);
    r->symbol = STATES[m.state].symbol;
    r->color = m.state == ML_FAILED ? UI_BAD : m.state == ML_READY ? UI_OK : m.state == ML_NAMES ? UI_WARN : UI_DIM;
}

static void refresh_list(void)
{
    static ml_item_t *items;
    static meeting_row_t *rows;
    if (!items) items = (ml_item_t *)heap_caps_malloc(sizeof(ml_item_t) * ML_MAX, MALLOC_CAP_SPIRAM);
    if (!rows) rows = (meeting_row_t *)heap_caps_malloc(sizeof(meeting_row_t) * ML_MAX, MALLOC_CAP_SPIRAM);
    int n = 0;
    bool online = false;
    const unsigned v = items && rows ? meeting_list_get(s_have, items, &n, &online) : s_have;
    if (v == s_have) return;
    s_have = v;
    memset(rows, 0, sizeof(*rows) * (size_t)n);
    for (int i = 0; i < n; i++) row(&rows[i], items[i]);
    meeting_list_view_set(rows, n, !online ? tr("No connection to the server, the list may be old.") : n ? "" : tr("No recordings yet"));
}

static void refresh(lv_timer_t *)
{
    if (s_list) {
        refresh_list();
        return;
    }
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

// Changes between the two screens of the app. Not from an event of an object: it would delete the object under its feet
static void show_screen(bool list)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clean(screen);
    s_list = list;
    s_have = 0;
    meeting_list_open(list);
    if (list) {
        meeting_list_view_create(screen);
        meeting_list_view_set(nullptr, 0, tr("One moment …"));
    } else {
        meeting_view_create(screen, [] { meeting_start(); }, meeting_stop,
                            [] { lv_async_call([](void *) { if (s_timer) show_screen(true); }, nullptr); });
    }
}

bool MeetingApp::run(void)
{
    close();
    show_screen(false);
    s_timer = lv_timer_create(refresh, 100, nullptr);
    refresh(nullptr);
    return s_timer != nullptr;
}

bool MeetingApp::back(void)
{
    if (s_list) {
        show_screen(false);
        refresh(nullptr);
        return true;
    }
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
    s_list = false;
    meeting_list_open(false);
    return true;
}

} // namespace esp_brookesia::apps
