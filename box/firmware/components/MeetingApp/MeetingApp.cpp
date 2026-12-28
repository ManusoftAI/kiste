#include "MeetingApp.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include "box_battery.h"
#include "box_ui.h"
#include "box_lang.h"
#include "box_power.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "meeting.h"
#include "meeting_list_view.h"
#include "meeting_page_view.h"
#include "meeting_upload.h"
#include "meeting_view.h"
#include "voice_engine.h"
#include "VoiceApp.hpp"
#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "MeetingApp"
#include "esp_lib_utils.h"

LV_IMG_DECLARE(img_app_voice);

namespace esp_brookesia::apps {

#define DARK_PERCENT 50   // almost everything is black: must be readable from across the table and hardly costs battery

static lv_timer_t *s_timer;
enum { RECORDER, LIST, PAGE };
static int s_screen;            // which one is shown
static unsigned s_have;         // version of the list on the display

static const char *note_text(const meet_status_t &st)
{
    if (st.state == MEET_RECORDING) return tr("To stop, hold the button\nor the right key for 2 seconds");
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
    if (!st.seconds) return tr("Records until you stop it,\nalso without Wi-Fi");
    switch (meeting_upload_state()) {
    case MEET_SENDING: return tr("On its way to the server …");
    case MEET_WAITING: return tr("It is on the microSD card and goes to the server when there is Wi-Fi.");
    default: return tr("It is on the server.");
    }
}

static void when_text(char *out, size_t n, const ml_item_t &m)
{
    if (!m.t) {
        snprintf(out, n, "%s", tr("Without a date"));
        return;
    }
    const time_t t = (time_t)m.t;
    struct tm tm;
    localtime_r(&t, &tm);
    char day[24];
    snprintf(day, sizeof(day), tr("%s, %d %s"), tr_day(tm.tm_wday), tm.tm_mday, tr_month(tm.tm_mon));
    snprintf(out, n, "%s  %d:%02d", day, tm.tm_hour, tm.tm_min);
}

static uint32_t state_text(char *out, size_t n, const ml_item_t &m, const char **symbol)   // returns the colour
{
    static const struct { const char *text, *symbol; } STATES[] = {
        {N_("On the microSD card"), LV_SYMBOL_SD_CARD},      {N_("On its way to the server …"), LV_SYMBOL_UPLOAD},
        {N_("Waits to be written down"), LV_SYMBOL_REFRESH}, {N_("Is being written down …"), LV_SYMBOL_EDIT},
        {N_("Could not be written down"), LV_SYMBOL_WARNING}, {N_("Nobody spoke"), LV_SYMBOL_MUTE},
        {N_("Speakers open"), LV_SYMBOL_OK},   {N_("Written down"), LV_SYMBOL_OK},
    };
    const char *state = tr(STATES[m.state].text);
    if (m.state != ML_NAMES || m.days < 0 || m.days > 3) snprintf(out, n, "%s", state);
    else if (m.days < 2) snprintf(out, n, tr("%s, sound only today"), state);
    else snprintf(out, n, tr("%s, sound for %d days"), state, m.days);
    *symbol = STATES[m.state].symbol;
    return m.state == ML_FAILED ? UI_BAD : m.state == ML_READY ? UI_OK : m.state == ML_NAMES ? UI_WARN : UI_DIM;
}

static void row(meeting_row_t *r, const ml_item_t &m)
{
    char when[40], state[80];
    when_text(when, sizeof(when), m);
    r->color = state_text(state, sizeof(state), m, &r->symbol);
    snprintf(r->title, sizeof(r->title), "%s", m.title[0] ? m.title : when);
    const bool long_state = m.state == ML_NAMES && m.days >= 0 && m.days <= 3;   // no room for the date as well
    if (m.title[0] && !long_state) snprintf(r->state, sizeof(r->state), "%s · %s", when, state);
    else snprintf(r->state, sizeof(r->state), "%s", state);
    if (m.seconds) meeting_time(r->length, sizeof(r->length), (uint32_t)m.seconds);
}

static void page(const ml_item_t &m, bool online)
{
    char when[40], length[16] = "", line[64], state[80];
    const char *symbol;
    when_text(when, sizeof(when), m);
    if (m.seconds) meeting_time(length, sizeof(length), (uint32_t)m.seconds);
    snprintf(line, sizeof(line), "%s%s%s", when, length[0] ? "  ·  " : "", length);
    meeting_page_t p = {};
    p.color = state_text(state, sizeof(state), m, &symbol);
    p.title = m.title[0] ? m.title : tr("Meeting");
    p.when = line;
    p.state = state;
    const bool empty = m.state == ML_SILENT || m.state == ML_FAILED;   // nothing to read, but it can be deleted by voice
    p.talk = online && (empty || m.state == ML_NAMES || m.state == ML_READY);
    p.note = p.talk && empty ? tr("There is nothing to read. Tap and say \"delete it\" if you do not need it.")
             : p.talk ? tr("Tap and talk: ask about it, have it summarised, filed or deleted, or say \"name the speakers\".")
             : !online ? tr("Only with a connection to the server.") : "";
    meeting_page_view_set(&p);
}

static ml_item_t *s_items;      // what the list shows
static int s_items_n;
static ml_item_t s_page;        // the one that is open
static bool s_direct;           // it opened by itself, after the gong: there is no list behind it
static bool s_list_first;       // it was opened with the list: no recorder behind that one

static void show_screen(int screen);

static void refresh_list(void)
{
    static meeting_row_t *rows;
    if (!s_items) s_items = (ml_item_t *)heap_caps_malloc(sizeof(ml_item_t) * ML_MAX, MALLOC_CAP_SPIRAM);
    if (!rows) rows = (meeting_row_t *)heap_caps_malloc(sizeof(meeting_row_t) * ML_MAX, MALLOC_CAP_SPIRAM);
    bool online = false;
    const unsigned v = s_items && rows ? meeting_list_get(s_have, s_items, &s_items_n, &online) : s_have;
    if (v == s_have) return;
    s_have = v;
    const int n = s_items_n;
    if (s_screen == PAGE) {
        for (int i = 0; i < n; i++) {
            if (strcmp(s_items[i].id, s_page.id) != 0) continue;
            s_page = s_items[i];
            return page(s_page, online);
        }
        if (online) show_screen(LIST);   // it has just been deleted
        return;                          // otherwise it is only at the server, and that one has not answered yet
    }
    memset(rows, 0, sizeof(*rows) * (size_t)n);
    for (int i = 0; i < n; i++) row(&rows[i], s_items[i]);
    meeting_list_view_set(rows, n, !online ? tr("No connection to the server, the list may be old.") : n ? "" : tr("No recordings yet"));
}

static void talk(void)
{
    char about[64], title[sizeof(ml_item_t::title)] = "";
    if (s_page.title[0]) strlcpy(title, s_page.title, sizeof(title));
    else when_text(title, sizeof(title), s_page);
    snprintf(about, sizeof(about), "meetings:%s", s_page.id);
    VoiceApp::openAbout(about, title);
}

// Another app may be opened on top of this one without closing or pausing it. Then the display belongs to that one:
// nothing may be drawn, and nobody looks at the list. From the timer, otherwise the app is in front anyway
static bool in_front(lv_timer_t *timer)
{
    static bool was;
    auto *app = timer ? static_cast<MeetingApp *>(lv_timer_get_user_data(timer)) : nullptr;
    const bool front = !app || app->getSystemContext()->getManager().getActiveApp() == app;
    if (front != was) {
        was = front;
        meeting_list_open(front && s_screen != RECORDER);
    }
    return front;
}

static void show_screen(int which);
static volatile int s_wish;   // what it was opened for: 1 = record, 2 = the list

// After the gong, with this app still open, mostly on "Saved": turn to the meeting it was about. A page that is being read
// stays, unless the display was off since: then somebody comes because of the gong. Without light no timer runs, that is
// how it is noticed.
static bool show_news(bool front)
{
    static uint32_t last;
    static bool woke;
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - last > 1500) woke = true;
    last = now;
    if (!front || box_power_screen() != BOX_SCREEN_ON) return false;
    const bool may = s_screen != PAGE || woke;
    woke = false;
    meet_status_t st;
    meeting_get(&st);
    if (!may || st.state != MEET_IDLE || !meeting_news(&s_page, true)) return false;
    s_direct = true;
    show_screen(PAGE);
    return true;
}

static void refresh(lv_timer_t *timer)
{
    if (!in_front(timer)) {
        show_news(false);   // not yet, it only keeps the time
        // It is being talked about. An answer may have changed or deleted it: find out now, so that whoever comes back
        // does not see the old page first
        static ve_state_t was;
        const ve_state_t is = ve_get_state();
        if (is != was && is == VE_DONE && s_screen == PAGE) meeting_list_ask();
        was = is;
        // While it records, the keys do nothing but switch on the light: behind another app nobody could stop it
        static int n;
        meet_status_t st;
        meeting_get(&st);
        if (st.state != MEET_IDLE && n++ % 5 == 0) {   // every 0.5 s, until it is in front
            auto *app = static_cast<MeetingApp *>(lv_timer_get_user_data(timer));
            systems::base::Context::AppEventData ev = {
                .id = app->getId(), .type = systems::base::Context::AppEventType::START, .data = nullptr,
            };
            app->getSystemContext()->sendAppEvent(&ev);
        }
        return;
    }
    if (const int wish = s_wish) {   // not earlier: only now the display belongs to this app
        s_wish = 0;
        meet_status_t st;
        meeting_get(&st);
        if (st.state == MEET_IDLE) {
            const int to = wish == 1 ? RECORDER : LIST;
            s_list_first = to == LIST;
            if (s_screen != to) show_screen(to);
            if (wish == 1) meeting_start();   // if it does not work, the screen says why
        }
    }
    if (timer && show_news(true)) return;
    if (s_screen != RECORDER) {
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
    v.key_ms = VoiceApp::heldAside();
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

static void later(int which)
{
    lv_async_call([](void *to) { if (s_timer) show_screen((int)(intptr_t)to); }, (void *)(intptr_t)which);
}

// Changes between the screens of the app. Not from an event of an object: it would delete the object under its feet, see later()
static void show_screen(int which)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clean(screen);
    s_screen = which;
    s_have = 0;
    meeting_list_open(which != RECORDER);
    if (which == PAGE) {
        meeting_page_view_create(screen, talk);
        page(s_page, true);   // until the server says something else
        refresh_list();
    } else if (which == LIST) {
        meeting_list_view_create(screen, [](int i) {
            if (i >= s_items_n) return;
            s_page = s_items[i];
            later(PAGE);
        });
        meeting_list_view_set(nullptr, 0, tr("One moment …"));
        s_direct = false;
        meeting_news(nullptr, true);   // here it can be seen
        refresh_list();
    } else {
        meeting_view_create(screen, [] { meeting_start(); }, meeting_stop,
                            [] { later(LIST); });
    }
}

static bool s_open_news;

// After the gong: whoever comes and looks sees at once what it was about. Never over something that is in use
static void look_for_news(lv_timer_t *timer)
{
    auto *app = static_cast<MeetingApp *>(lv_timer_get_user_data(timer));
    if (box_power_screen() != BOX_SCREEN_ON || !meeting_news(nullptr, false)) return;
    if (s_timer && s_screen == PAGE) return;   // open behind the voice app: that meeting is being talked about
    auto *ctx = app->getSystemContext();
    auto *active = ctx->getManager().getActiveApp();
    if (active == app) return;   // show_news() does it
    if (active && (active != VoiceApp::requestInstance() || !ve_resting())) return;
    s_open_news = !s_timer;      // still open: it only comes to the front, run() is not called
    systems::base::Context::AppEventData ev = {
        .id = app->getId(), .type = systems::base::Context::AppEventType::START, .data = nullptr,
    };
    ctx->sendAppEvent(&ev);
}

void MeetingApp::ask(bool record) { s_wish = record ? 1 : 2; }

void MeetingApp::ready(void)
{
    box_power_set_alarm_cb(meeting_alarm);
    lv_timer_create(look_for_news, 500, requestInstance());
}

bool MeetingApp::run(void)
{
    close();
    s_direct = s_open_news && meeting_news(&s_page, true);
    s_open_news = s_list_first = false;
    show_screen(s_direct ? PAGE : RECORDER);
    s_timer = lv_timer_create(refresh, 100, this);
    refresh(nullptr);
    return s_timer != nullptr;
}

bool MeetingApp::back(void)
{
    if (s_screen != RECORDER && !s_direct && !(s_screen == LIST && s_list_first)) {
        show_screen(s_screen == PAGE ? LIST : RECORDER);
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
    s_screen = RECORDER;
    meeting_list_open(false);
    return true;
}

} // namespace esp_brookesia::apps
