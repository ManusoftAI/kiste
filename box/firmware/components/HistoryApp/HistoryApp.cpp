#include "HistoryApp.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include "VoiceApp.hpp"
#include "box_lang.h"
#include "esp_heap_caps.h"
#include "history_load.h"
#include "history_view.h"
#include "voice_engine.h"
#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "HistoryApp"
#include "esp_lib_utils.h"

LV_IMG_DECLARE(img_app_voice);

namespace esp_brookesia::apps {

#define SURE_MS 3000   // so long "Delete?" waits for the second tap

static lv_timer_t *s_timer;
static ui_look_t s_look = UI_ASK, s_next = UI_ASK;
static bool s_page, s_busy;            // one is open; something is being done with it
static bool s_wish;                    // opened again while it was still there behind another app: run() is not called then
static uint32_t s_sure;                // "Delete?" since then
static uint32_t s_said;                // what has become of the text is shown since then
static bool s_inserts;
static unsigned s_have;
static hl_info_t s_info;
static hp_item_t s_one;
static struct { hp_item_t items[HP_ITEMS]; history_row_t rows[HP_ITEMS]; hp_turn_t turns[HP_TURNS]; char text[HL_WHOLE]; } *s_m;   // PSRAM

static void when_text(char *out, size_t n, int64_t at)
{
    const time_t t = (time_t)at;
    struct tm tm;
    localtime_r(&t, &tm);
    char day[24];
    snprintf(day, sizeof(day), tr("%s, %d %s"), tr_day(tm.tm_wday), tm.tm_mday, tr_month(tm.tm_mon));
    snprintf(out, n, "%s  %d:%02d", day, tm.tm_hour, tm.tm_min);
}

static const char *problem(void)
{
    switch (s_info.state) {
    case HL_LOADING: return tr("One moment …");
    case HL_NO_KIDS: return tr("The kids mode is not set up on the server");
    case HL_GONE: return tr("It is no longer there.");
    case HL_OLD: return tr("The server needs an update for that");
    default: return tr("No connection to the server");
    }
}

// Whoever takes the box after somebody else has talked to it must not read what the owner talks about
static bool private_now(void) { return s_look != UI_KIDS && ve_stranger(); }

static void tapped(void)
{
    if (s_busy) return;
    if (s_look != UI_DICTATION) {
        s_busy = true;
        hl_go_on();
    } else if (!s_sure) {
        s_sure = lv_tick_get() | 1;
        history_page_button(tr("Delete?"), true);
    } else {
        s_sure = 0;
        s_busy = true;
        hl_delete();
    }
}

// Word for word as it was, nobody is asked for it. The left key leads back here
static void read_out(int i)
{
    if (s_busy || i >= s_info.n || !s_m->turns[i].job[0]) return;
    ve_set_mode(s_look == UI_KIDS ? VE_KIDS : VE_ASK);
    VoiceApp::openAgain(s_m->turns[i].job, s_look == UI_KIDS);
}

static void insert(void)
{
    if (s_busy) return;
    s_sure = 0;
    s_busy = s_inserts = true;
    history_page_button(tr("Delete"), false);
    history_page_says(tr("One moment …"));
    hl_insert();
}

static void show_list(void);

static void show_page(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clean(screen);
    char when[40];
    when_text(when, sizeof(when), s_one.t);
    s_page = true;
    s_busy = s_inserts = false;
    s_sure = s_said = s_have = 0;
    history_page_create(screen, when, s_look, s_look == UI_DICTATION ? tr("Delete") : tr("Go on with it"), tapped);
    if (s_look == UI_DICTATION) history_page_second(tr("Insert"), insert);
    history_page_note(tr("One moment …"));
    hl_open(s_one.id);
}

static void open_row(int i)
{
    if (i >= s_info.n) return;
    s_one = s_m->items[i];
    lv_async_call([](void *) { if (s_timer) show_page(); }, nullptr);   // not from an event of an object that is deleted by it
}

static void show_list(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clean(screen);
    s_page = s_busy = false;
    s_have = 0;
    history_list_create(screen, s_look == UI_DICTATION ? tr("Dictations") : tr("Conversations"), s_look, open_row);
    history_list_set(nullptr, 0, tr("One moment …"));
}

static void fill_list(void)
{
    const int n = s_info.state == HL_READY ? s_info.n : 0;
    for (int i = 0; i < n; i++) {
        const hp_item_t &it = s_m->items[i];
        history_row_t &r = s_m->rows[i];
        strlcpy(r.text, it.text, sizeof(r.text));
        r.on = it.on;
        when_text(r.detail, sizeof(r.detail), it.t);
        if (s_look == UI_DICTATION) continue;
        const size_t at = strlen(r.detail);
        if (it.n == 1) snprintf(r.detail + at, sizeof(r.detail) - at, "  ·  %s", tr("1 question"));
        else snprintf(r.detail + at, sizeof(r.detail) - at, tr("  ·  %d questions"), it.n);
    }
    char note[96] = "";
    if (s_info.state != HL_READY) strlcpy(note, problem(), sizeof(note));
    else if (s_look != UI_DICTATION) strlcpy(note, n ? "" : tr("No conversations yet"), sizeof(note));
    else if (!n) strlcpy(note, tr("Nothing dictated yet"), sizeof(note));
    else if (s_info.days) snprintf(note, sizeof(note), tr("Deleted after %d days"), s_info.days);
    history_list_set(s_m->rows, n, note);
}

static void begin(void)
{
    s_wish = false;
    s_look = s_next;
    show_list();
    hl_list(s_look == UI_DICTATION ? HL_TEXTS : s_look == UI_KIDS ? HL_KIDS : HL_TALKS);
}

static void refresh(lv_timer_t *timer)
{
    auto *app = static_cast<HistoryApp *>(lv_timer_get_user_data(timer));
    static bool locked, behind;
    if (app->getSystemContext()->getManager().getActiveApp() != app) {   // the voice app lies on top: the display belongs to that one
        behind = true;
        return;
    }
    if (s_wish) {
        behind = false;
        begin();
    }
    if (behind) {   // it may just have been talked about. If not, the page stays where it was
        behind = false;
        if (s_page) hl_look();
    }
    if (private_now()) {
        if (!locked) {
            show_list();
            history_list_set(nullptr, 0, tr("Somebody else spoke last. Ask something yourself, then the list is here again."));
        }
        locked = true;
        return;
    }
    if (locked) {
        locked = false;
        show_list();
    }
    if (s_page) {
        const int done = s_busy ? hl_done() : 0;
        if (done) s_busy = false;
        if (done && s_inserts) {
            s_inserts = false;
            s_said = lv_tick_get() | 1;
            history_page_says(done == HL_NOBODY ? tr("No computer is waiting for it") : done > 0 ? tr("Inserted on the computer") : tr("That did not work"));
            return;
        }
        if (s_said && lv_tick_elaps(s_said) > SURE_MS) {
            s_said = 0;
            history_page_says(nullptr);
        }
        if (done > 0 && s_look == UI_DICTATION) {
            show_list();
            hl_open(nullptr);
            return;
        }
        if (done > 0) {
            ve_set_mode(s_look == UI_KIDS ? VE_KIDS : VE_ASK);
            VoiceApp::openAbout("", "");   // listens at once, and the left key leads back here
            return;
        }
        if (done < 0) history_page_button(tr("That did not work"), false);
        if (s_sure && lv_tick_elaps(s_sure) > SURE_MS) {
            s_sure = 0;
            history_page_button(tr("Delete"), false);
        }
        const unsigned v = hl_page(s_have, &s_info, s_m->turns, s_m->text);
        if (v == s_have) return;
        s_have = v;
        if (s_info.state != HL_READY) history_page_note(problem());
        else if (s_look == UI_DICTATION) history_page_text(s_m->text);
        else history_page_turns(s_m->turns, s_info.n, read_out);
        return;
    }
    const unsigned v = hl_items(s_have, &s_info, s_m->items);
    if (v == s_have) return;
    s_have = v;
    fill_list();
}

HistoryApp *HistoryApp::requestInstance()
{
    static HistoryApp *instance = new HistoryApp();
    return instance;
}

HistoryApp::HistoryApp() : App(tr("Conversations"), &img_app_voice, true, false, false) {}

void HistoryApp::which(ui_look_t look)
{
    s_next = look;
    s_wish = true;
}

bool HistoryApp::init(void)
{
    s_m = static_cast<decltype(s_m)>(heap_caps_calloc(1, sizeof(*s_m), MALLOC_CAP_SPIRAM));
    return s_m && hl_start();
}

bool HistoryApp::run(void)
{
    close();
    begin();
    s_timer = lv_timer_create(refresh, 100, this);
    return s_timer != nullptr;
}

bool HistoryApp::back(void)
{
    if (s_page) {
        show_list();
        hl_open(nullptr);
        return true;
    }
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool HistoryApp::close(void)
{
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = nullptr;
    hl_stop();
    return true;
}

} // namespace esp_brookesia::apps
