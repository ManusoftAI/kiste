// Start screen of the box: the switch for what becomes of what is said (modes_view.c), the button for it, the list of what was before,
// quota, apps, settings. The same as the window of the app for the computer. The design says whether with one large round button
// (page_ball), as tiles (page_tiles) or below a large clock (page_clock).
//
// It is a layer of its own above Brookesia's icon grid (lv_layer_top), Waveshare's code stays
// unchanged, the grid is never seen. Swipe left = the next one of the switch, and behind the last one pages with large tiles (tiles_view.c),
// swipe right = back, BOOT = to the beginning.
// Swipes are recognised at the touch input itself (press/release), not with LVGL gestures: those ended up
// at lv_layer_top instead of here.
// An app opened from here returns to the same page when it is closed.
#include <atomic>
#include "box_tune.h"
#include "box_lang.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include "lvgl.h"
#include "esp_brookesia.hpp"
#include "systems/phone/esp_brookesia_phone.hpp"
#include "box_ui.h"
#include <initializer_list>
#include "box_battery.h"
#include "voice_engine.h"
#include "cursor_target.h"
#include "VoiceApp.hpp"
#include "idle_view.h"
#include "tiles_view.h"
#include "modes_view.h"
#include "swipe.h"
#include "esp_log.h"
#include "box_config.h"
#include "box_power.h"
#include "StartScreen.hpp"
#include "usage_view.hpp"
#include "usage_text.h"
#include "esp_wifi.h"
#include "nvs.h"

extern "C" bool box_wg_wanted(void);      // box_service: tunnel needed for the current Wi-Fi and the chosen server
extern "C" bool box_wg_connected(void);   // box_service: handshake is done

namespace esp_brookesia::apps {

using systems::base::App;
using systems::base::Context;

#define SYM_GEAR LV_SYMBOL_SETTINGS

static std::atomic<int> s_page{0};         // 0 = start page, from 1 on the pages with tiles
static int s_shown_page;
static int s_server;                      // server seen last (cfg_server_id)
static Context *s_ctx;
static App *s_voice, *s_usage, *s_settings;
static lv_obj_t *s_first;                            // the start page without the header
static lv_obj_t *s_talk, *s_ball, *s_symbol, *s_word;   // the button to talk: a card with a symbol and a word, or a round one
static lv_obj_t *s_hint;                             // what waits, what is missing, with which server: below the word of the list, on a card below its own
static int s_word_x;                                 // where the word on the card begins
static lv_obj_t *s_list;                             // word on the button for the list, or what was just dictated
static lv_obj_t *s_go;                               // and then the arrow beside it
static lv_area_t s_row, s_text_row;                  // where the button is with the word, and with a text
static char s_text[160];                             // the text on it, "" = the word
static char s_news[128];                             // and what is in s_hint
static bool s_text_new;
static App *s_meeting, *s_lists;                     // may be missing
static void (*s_meeting_wish)(bool record), (*s_lists_wish)(ui_look_t look);
static bool s_meets;                                 // the switch is on "meeting". Everything else is known to the voice engine
static ui_look_t s_look;                             // what is shown
static char s_with[48], s_wait[64];                  // see s_hint
static lv_obj_t *s_layer, *s_root, *s_clock, *s_date, *s_card_name;
static lv_obj_t *s_status, *s_wg, *s_wifi, *s_bat;   // status line at the top right
static lv_obj_t *s_place;                            // status line: where the server is, if not at home
static lv_obj_t *s_val[2], *s_sub[2];
static lv_obj_t *s_mini;                             // design with the round button: the first quota inside a small ring
static lv_obj_t *s_big;                              // design with the large clock
static const ui_theme_t *s_theme;                    // the one it is drawn in
static bool s_fresh;                                 // just drawn: fill in everything
static ui_ring_t s_ring[2];
static uint32_t s_seen_seq = UINT32_MAX;

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    return l;
}

static void update_clock(void);
static void update_usage(bool force);
static void update_hint(void);
static void pick(ui_look_t look);

static lv_point_t s_down;   // where the finger touched the screen

static void open_app(App *app)
{
    if (!s_ctx || !app) return;
    Context::AppEventData ev = {
        .id = app->getId(),
        .type = Context::AppEventType::START,
        .data = nullptr,
    };
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    s_ctx->sendAppEvent(&ev);
}

void start_screen_open(App *app)
{
    lv_timer_t *t = lv_timer_create([](lv_timer_t *t) { open_app(static_cast<App *>(lv_timer_get_user_data(t))); }, 1500, app);
    lv_timer_set_repeat_count(t, 1);
}

static void click_cb(lv_event_t *e)
{
    open_app(static_cast<App *>(lv_event_get_user_data(e)));
}

static ui_look_t look_now(void)
{
    if (s_meets) return UI_MEETING;
    const ve_mode_t m = ve_get_mode();
    return m == VE_KIDS ? UI_KIDS : m == VE_DICTATE ? UI_DICTATION : UI_ASK;
}

// The button to talk: a tap records until the next tap, holding it records until the finger is gone
static void talk_cb(lv_event_t *e)
{
    if (s_meets) {
        if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;
        s_meeting_wish(true);
        open_app(s_meeting);
        return;
    }
    const bool held = lv_event_get_code(e) == LV_EVENT_LONG_PRESSED;
    if (held) {
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        if (touch_kind(p.x - s_down.x, p.y - s_down.y) != TOUCH_TAP) return;   // slow swipe
    }
    VoiceApp::talk(held);
    open_app(s_voice);
}

static void list_cb(lv_event_t *)
{
    if (s_meets) s_meeting_wish(false);
    else s_lists_wish(look_now());
    open_app(s_meets ? s_meeting : s_lists);
}

static void talk_button(lv_obj_t *b)
{
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, talk_cb, LV_EVENT_SHORT_CLICKED, nullptr);   // CLICKED would come after holding, too
    lv_obj_add_event_cb(b, talk_cb, LV_EVENT_LONG_PRESSED, nullptr);
}

// The large clock takes the place of the header, but only on the first page
static void header_place(void)
{
    const bool big = s_big && s_page == 0;
    if (big) lv_obj_add_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(s_status, big ? LV_ALIGN_TOP_MID : LV_ALIGN_TOP_RIGHT, big ? 0 : -24, big ? 104 : 30);
}

static void page_show(void)
{
    if (s_shown_page == s_page) return;
    s_shown_page = s_page;
    if (s_page == 0) lv_obj_remove_flag(s_first, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_first, LV_OBJ_FLAG_HIDDEN);
    tiles_show(s_page);
    header_place();
}

// After an app Brookesia shows its icon grid: cover it in the same go, otherwise it flashes until the next timer
static void main_loaded(lv_event_t *)
{
    page_show();
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    update_clock();
    update_usage(true);
    usage_request_refresh();
}

// Swipe: compare start and end point at the touch input. Only a finger that hardly moved is a tap:
// otherwise short or slanted swipes would open the app below.
static bool s_no_tap;
static bool s_waking;   // a touch on the idle picture: only brings back the start screen

static void indev_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        s_down = p;
        s_no_tap = false;
        s_waking = idle_view_visible();
    } else if (code == LV_EVENT_RELEASED) {
        if (s_waking) return;
        if (lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN)) return;   // in an app
        const touch_t kind = touch_kind(p.x - s_down.x, p.y - s_down.y);
        s_no_tap = kind != TOUCH_TAP;
        static const char *const names[] = {"tap", "swipe left", "swipe right", "neither"};
        ESP_LOGI("start", "touch %d/%d: %s", (int)(p.x - s_down.x), (int)(p.y - s_down.y), names[kind]);
        if (modes_choosing()) return modes_choose(kind == TOUCH_TAP);   // the tap itself is still to come
        if (kind != TOUCH_LEFT && kind != TOUCH_RIGHT) return;
        const ui_look_t now = look_now(), to = s_page ? now : modes_beside(now, kind == TOUCH_LEFT ? 1 : -1, s_meeting);
        if (to != now) return pick(to);
        if (kind == TOUCH_LEFT && s_page < tiles_pages()) s_page++;
        if (kind == TOUCH_RIGHT && s_page > 0) s_page--;
        page_show();
    } else if (code == LV_EVENT_CLICKED || code == LV_EVENT_SHORT_CLICKED) {
        if (s_no_tap) lv_indev_stop_processing(indev);
    }
}

static void go_home(void)   // BOOT key without an open app (from the key task, under the LVGL lock)
{
    s_page = 0;
    page_show();
    pick(UI_ASK);
}

static void update_clock(void)
{
    time_t now = time(nullptr);
    struct tm lt;
    localtime_r(&now, &lt);
    char buf[64];
    if (lt.tm_year + 1900 < 2025) {
        lv_label_set_text(s_clock, "--:--");
        buf[0] = 0;
    } else {
        snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
        lv_label_set_text(s_clock, buf);
        snprintf(buf, sizeof(buf), tr("%s, %d %s"), tr_day(lt.tm_wday), lt.tm_mday, tr_month(lt.tm_mon));
    }
    lv_label_set_text(s_date, buf);
    if (s_big && strcmp(lv_label_get_text(s_big), lv_label_get_text(s_clock)) != 0) lv_label_set_text(s_big, lv_label_get_text(s_clock));

    // WireGuard: green = tunnel up, orange = being set up, otherwise not visible
    bool wg_on = box_wg_wanted(), wg_ok = wg_on && box_wg_connected();
    if (wg_on) {
        lv_obj_remove_flag(s_wg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_text_color(s_wg, lv_color_hex(wg_ok ? UI_OK : UI_WARN), 0);
    } else {
        lv_obj_add_flag(s_wg, LV_OBJ_FLAG_HIDDEN);
    }
    // Wi-Fi: white = connected (dimmed if weak), dark grey = none
    wifi_ap_record_t ap = {};
    uint32_t wc = UI_OFF;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) wc = ap.rssi >= -75 ? UI_FG : UI_DIM;
    lv_obj_set_style_text_color(s_wifi, lv_color_hex(wc), 0);

    int pct = -1, mv = 0;
    bool chg = false;
    char line[32] = "";
    if (box_battery_get(&pct, &mv, &chg) && pct >= 0) {
        snprintf(line, sizeof(line), "%s%d %%", chg ? LV_SYMBOL_CHARGE " " : "", pct);
    }
    lv_label_set_text(s_bat, line);

    const int held = ve_held();
    char wait[64] = "";
    if (held > 0) {
        snprintf(wait, sizeof(wait), "%d %s", held, held == 1 ? tr("answer waiting") : tr("answers waiting"));
    }
    if (ve_has_new()) snprintf(wait, sizeof(wait), tr("New answer"));
    strcpy(s_wait, wait);
    update_hint();
    idle_view_set(lv_label_get_text(s_clock), line, pct >= 0 && pct <= cfg_tune(TUNE_battery_warning) && !chg, wait);
    lv_obj_set_style_text_color(s_bat, lv_color_hex(pct >= 0 && pct <= cfg_tune(TUNE_battery_warning) && !chg ? UI_BAD : UI_FG), 0);
}

// Last successful request in NVS, so that the tile is not empty after start/wake-up
struct UsageCache {
    uint32_t magic;
    int64_t saved_at;      // Unix time when saved, 0 = clock was not set
    UsageView v;
};
static constexpr uint32_t USAGE_CACHE_MAGIC = 0x55534731;   // "USG1"
static UsageCache s_cache;
static bool s_cache_loaded, s_cache_valid;

static const char *cache_key(void)   // each server has its own values
{
    static char k[16];
    if (s_server == 1) return "last";
    snprintf(k, sizeof(k), "last.%d", s_server);
    return k;
}

static void cache_load(void)
{
    s_cache_loaded = true;
    nvs_handle_t h;
    if (nvs_open("usage", NVS_READONLY, &h) != ESP_OK) return;
    size_t len = sizeof(s_cache);
    if (nvs_get_blob(h, cache_key(), &s_cache, &len) == ESP_OK && len == sizeof(s_cache)
        && s_cache.magic == USAGE_CACHE_MAGIC && s_cache.v.n > 0) {
        s_cache_valid = true;
    }
    nvs_close(h);
}

static void cache_save(const UsageView &v)
{
    time_t now = time(nullptr);
    // Spare the flash: only with new values or every 10 min (used to be at every redraw, every 30 s)
    if (s_cache_valid && s_cache.v.n == v.n && now - (time_t)s_cache.saved_at < 600 && now >= (time_t)s_cache.saved_at) {
        bool same = strcmp(s_cache.v.name, v.name) == 0;
        for (int i = 0; i < v.n && same; i++) {
            same = s_cache.v.l[i].used == v.l[i].used && strcmp(s_cache.v.l[i].value, v.l[i].value) == 0 && s_cache.v.l[i].blocked == v.l[i].blocked &&
                   strcmp(s_cache.v.l[i].label, v.l[i].label) == 0;
        }
        if (same) return;
    }
    s_cache.magic = USAGE_CACHE_MAGIC;
    s_cache.saved_at = now > 1735689600 ? (int64_t)now : 0;   // the clock only counts as set from 2025 on
    s_cache.v = v;
    s_cache_valid = true;
    nvs_handle_t h;
    if (nvs_open("usage", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, cache_key(), &s_cache, sizeof(s_cache));
    nvs_commit(h);
    nvs_close(h);
}

static void cache_stamp(char *buf, size_t n)
{
    if (!s_cache.saved_at) { snprintf(buf, n, tr("old data")); return; }
    time_t t = (time_t)s_cache.saved_at, now = time(nullptr);
    struct tm a, b;
    localtime_r(&t, &a);
    localtime_r(&now, &b);
    if (a.tm_yday == b.tm_yday && a.tm_year == b.tm_year) {
        strftime(buf, n, tr("as of %H:%M"), &a);
    } else {
        strftime(buf, n, tr("as of %m/%d %H:%M"), &a);
    }
}

static bool known(const UsageLimitView &x) { return x.used >= 0 || x.value[0]; }

// Only one quota, e.g. money per month: no empty second ring
static void ring_show(int i, bool show)
{
    if (show) lv_obj_remove_flag(s_ring[i].arc, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_ring[i].arc, LV_OBJ_FLAG_HIDDEN);
}

// Round button: only a small ring is there, with a percentage or an amount
static void mini_show(const UsageView &v)
{
    if (!s_mini) return;
    char buf[24] = "";
    if (v.n > 0 && v.l[0].used >= 0) snprintf(buf, sizeof(buf), "%d", (int)(v.l[0].used * 100 + 0.5f));
    if (strcmp(lv_label_get_text(s_mini), buf) != 0) lv_label_set_text(s_mini, buf);
}

static void update_usage(bool force)
{
    UsageView v = {};
    usage_view(v);
    if (!force && v.seq == s_seen_seq) return;
    s_seen_seq = v.seq;
    if (!s_cache_loaded) cache_load();
    ring_show(1, (v.n > 0 ? v.n : s_cache_valid ? s_cache.v.n : 2) > 1);
    bool fresh = v.n > 0 && known(v.l[0]);
    if (fresh) {
        cache_save(v);
    } else if (s_cache_valid) {
        // Old value, grey, with a time stamp instead of the time left
        mini_show(s_cache.v);
        lv_label_set_text(s_card_name, s_cache.v.name);
        char stamp[32];
        cache_stamp(stamp, sizeof(stamp));
        for (int i = 0; i < 2; i++) {
            char buf[64];
            if (i < s_cache.v.n && known(s_cache.v.l[i])) {
                const UsageLimitView &x = s_cache.v.l[i];
                ui_ring_set(&s_ring[i], x.used, -1, false);
                used_text(buf, sizeof(buf), x.used, x.value);
                lv_label_set_text(s_val[i], buf);
                lv_obj_set_style_text_color(s_val[i], lv_color_hex(UI_DIM), 0);
                snprintf(buf, sizeof(buf), "%s · %s", x.of[0] ? x.of : x.label, stamp);
                lv_label_set_text(s_sub[i], buf);
            } else {
                ui_ring_set(&s_ring[i], 0, -1, false);
                lv_label_set_text(s_val[i], "");
                lv_label_set_text(s_sub[i], "");
            }
        }
        return;
    }
    mini_show(v);
    lv_label_set_text(s_card_name, v.name);
    for (int i = 0; i < 2; i++) {
        char buf[64];
        if (i < v.n && known(v.l[i])) {
            const UsageLimitView &x = v.l[i];
            bool alarm = x.blocked || x.used >= 0.9f;
            ui_ring_set(&s_ring[i], x.used, -1, alarm);   // the time mark is only in the app
            used_text(buf, sizeof(buf), x.used, x.value);
            lv_label_set_text(s_val[i], buf);
            lv_obj_set_style_text_color(s_val[i],
                lv_color_hex(alarm ? UI_BAD : ui_theme()->ring[i]), 0);
            snprintf(buf, sizeof(buf), "%s · %s", x.of[0] ? x.of : x.label, x.blocked ? tr("used up") : x.reset);
            lv_label_set_text(s_sub[i], buf);
        } else {
            ui_ring_set(&s_ring[i], 0, -1, false);
            lv_label_set_text(s_val[i], i == 0 ? "-" : "");
            lv_label_set_text(s_sub[i], i == 0 ? tr("loading ...") : "");
        }
    }
}

static void server_check(void)   // switched?
{
    const int id = cfg_server_id();
    static int shown_place = -1;
    const int place = cfg_server_place(id);
    static const cfg_server_t *shown;
    const cfg_server_t *s = cfg_server();   // a different pointer also if its address was changed
    if (s == shown && place == shown_place && !s_fresh) return;
    s_fresh = false;
    const bool switched = shown && s != shown;
    shown = s;
    s_server = id;
    shown_place = place;
    s_with[0] = 0;
    if (cfg_server() != cfg_server_home() || place == PLACE_WORK) {
        snprintf(s_with, sizeof(s_with), tr("%s  with %s"), ui_place_symbol(place), cfg_server()->name);
    }
    lv_label_set_text(s_place, place == PLACE_HOME || !cfg_server()->url[0] ? "" : ui_place_symbol(place));
    update_hint();
    if (!switched) return;
    s_cache_loaded = s_cache_valid = false;
    usage_server_changed();
}

static void draw(void);

static const char *word_of(ui_look_t look)
{
    const bool command = ui_theme()->commands;   // no language: a command
    switch (look) {
    case UI_DICTATION: return command ? "> dictate_" : tr("Dictate");
    case UI_MEETING: return command ? "> record_" : tr("Record");
    case UI_KIDS: return command ? "> kids_" : tr("Kids");
    default: return command ? "> ask_" : tr("Ask");
    }
}

// Below the large button is only one thing: the button for the list, or what was just dictated, which leads there, too.
// How to use it stands nowhere: only news do, below the word of the button, which grows for them
static void show_list(const char *text, const char *news)
{
    if (!s_list || (strcmp(s_text, text) == 0 && strcmp(s_news, news) == 0 && !s_text_new)) return;
    s_text_new = false;
    strlcpy(s_text, text, sizeof(s_text));
    strlcpy(s_news, news, sizeof(s_news));
    lv_obj_t *b = lv_obj_get_parent(s_list);
    const lv_area_t &r = text[0] ? s_text_row : s_row;
    const int w = lv_area_get_width(&r), h = lv_area_get_height(&r);
    const lv_font_t *font = ui_font(text[0] && h < 64 ? 16 : 20);
    lv_obj_set_pos(b, r.x1, r.y1);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_text_font(s_list, font, 0);
    if (text[0]) {
        lv_obj_set_size(s_list, w - 20 - 44, 2 * lv_font_get_line_height(font));
        lv_label_set_long_mode(s_list, LV_LABEL_LONG_DOT);
        lv_label_set_text(s_list, s_text);
        lv_obj_align(s_list, LV_ALIGN_LEFT_MID, 20, 0);
        lv_obj_remove_flag(s_go, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(s_go, LV_ALIGN_RIGHT_MID, -16, 0);
    } else {
        lv_obj_set_size(s_list, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_label_set_text(s_list, s_look == UI_DICTATION ? tr("Dictations") : s_look == UI_MEETING ? tr("Recordings") : tr("Conversations"));
        lv_obj_center(s_list);
        lv_obj_add_flag(s_go, LV_OBJ_FLAG_HIDDEN);
    }
    if (!s_ball) return;   // a card has them itself
    lv_label_set_text(s_hint, text[0] ? "" : news);
    if (text[0] || !news[0]) return;
    const int line = lv_font_get_line_height(ui_font(16)), lines = strchr(news, '\n') ? 2 : 1, high = 40 + lines * line;
    lv_obj_set_pos(b, 80, r.y1 + (h - high) / 2);
    lv_obj_set_size(b, 320, high);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, 8);
    lv_obj_set_size(s_hint, 300, lines * line);
    lv_obj_align(s_hint, LV_ALIGN_TOP_MID, 0, 33);
}

// "Auto" is the computer used last, then come those that are there, and a chosen one that is not
static char s_goals[MODES_ROWS][40];
static ct_target_t s_offered;

static void goal_cb(int i)
{
    if (i <= s_offered.n) ct_choose(i ? s_offered.names[i - 1] : "");
    update_hint();
}

static void show_goals(const ct_target_t &t)
{
    static_assert(MODES_ROWS >= CT_NAMES + 2);
    const char *names[MODES_ROWS];
    int n = 0, at = 0;
    s_offered = t;
    if (t.several) {
        strcpy(s_goals[n++], "Auto");
        for (int i = 0; i < t.n; i++) {
            if (t.chosen && strcmp(t.name, t.names[i]) == 0) at = n;
            strcpy(s_goals[n++], t.names[i]);
        }
        if (t.chosen && !t.there) {
            at = n;
            snprintf(s_goals[n++], sizeof(s_goals[0]), tr("%s missing"), t.name);
        }
    }
    for (int i = 0; i < n; i++) names[i] = s_goals[i];
    modes_goals(names, n, at, goal_cb);
}

static void update_hint(void)
{
    if (!s_hint) return;
    char line[192] = "", missing[64] = "", text[sizeof(s_text)] = "";
    ct_target_t target = {};
    if (s_look == UI_DICTATION) {
        ct_target(&target);
        if (target.chosen && !target.there) snprintf(missing, sizeof(missing), tr("%s missing"), target.name);
        else if (!s_wait[0]) ve_dictated(text, sizeof(text));
    }
    show_goals(target);
    char goes[72] = "";   // on a card the computer stands in the button, above the news
    if (!s_ball && target.name[0]) snprintf(goes, sizeof(goes), LV_SYMBOL_RIGHT " %s", missing[0] ? missing : target.name);
    const char *parts[] = {s_ball ? missing : goes, s_wait, s_with};
    int lines = 0;
    for (const char *p : parts) {
        if (!p[0] || lines == 2) continue;   // there is room for two
        if (lines++) strlcat(line, "\n", sizeof(line));
        strlcat(line, p, sizeof(line));
    }
    show_list(text, s_ball ? line : "");
    if (s_ball) {
        ui_ball_word(s_ball, target.name);
        lv_obj_set_style_text_color(s_hint, lv_color_hex(s_wait[0] || missing[0] ? UI_WARN : UI_DIM), 0);
        return;
    }
    if (strcmp(lv_label_get_text(s_hint), line) != 0) lv_label_set_text(s_hint, line);
    lv_obj_align(s_word, LV_ALIGN_LEFT_MID, s_word_x, line[0] ? -22 : 0);
}

static void show_look(void)
{
    s_look = look_now();
    modes_set(s_look);
    if (s_ball) {
        ui_ball_look(s_ball, s_look);
    } else {
        ui_accent_look(s_talk, s_look);
        lv_label_set_text(s_symbol, ui_look_symbol(s_look));
        lv_label_set_text(s_word, word_of(s_look));
    }
    if (s_list) {
        s_text_new = true;
        if (s_meets ? s_meeting : s_lists) lv_obj_remove_flag(lv_obj_get_parent(s_list), LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(lv_obj_get_parent(s_list), LV_OBJ_FLAG_HIDDEN);
    }
    update_hint();
}

static void pick(ui_look_t look)
{
    s_meets = look == UI_MEETING && s_meeting;
    ve_set_mode(look == UI_KIDS ? VE_KIDS : look == UI_DICTATION ? VE_DICTATE : VE_ASK);
    modes_choose(false);
    show_look();
}

void start_screen_pick(ui_look_t look)
{
    if (!s_root) return;
    s_page = 0;
    pick(look);
}

static void timer_cb(lv_timer_t *)
{
    if (s_theme != ui_theme()) {   // another design was chosen
        lv_obj_t *old = s_root;
        const bool hidden = lv_obj_has_flag(old, LV_OBJ_FLAG_HIDDEN);
        draw();
        if (hidden) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete(old);
    }
    server_check();
    if (s_look != look_now()) show_look();   // it has ended by itself
    // Visible when no app is open
    const App *app = s_ctx ? s_ctx->getManager().getActiveApp() : nullptr;
    const bool show = app == nullptr;
    const bool was_idle = idle_view_visible();
    page_show();
    bool hidden = lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    if (show && hidden) {
        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        update_clock();
        update_usage(true);
        usage_request_refresh();
    } else if (!show && !hidden) {
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
    // Status bar and gesture bar are in the same system layer and
    // like to slip to the front again: Start C always stays on top
    if (show && !was_idle) {
        lv_obj_t *top = lv_obj_get_parent(s_root);
        if (lv_obj_get_index(s_root) != (int32_t)lv_obj_get_child_count(top) - 1) {
            lv_obj_move_foreground(s_root);
        }
    }
    // Dimmed: idle picture, also after an answer, when the voice app is still open. Other apps stay readable.
    // When woken by finger it goes only after the release, otherwise the finger would hit a button
    bool pressed = false;
    for (lv_indev_t *i = lv_indev_get_next(nullptr); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) pressed = true;
    }
    const bool may = show || (app == s_voice && ve_resting());
    idle_view_show(may && (box_power_screen() == BOX_SCREEN_DIM || (was_idle && pressed)));
    if (!was_idle && idle_view_visible()) {
        box_power_dim_level(20);   // almost everything black: may be brighter than apps
        update_clock();
    }
    if (!show && !idle_view_visible()) return;
    idle_view_tick();
    static uint32_t n = 0;
    if (++n % 10 == 0) {                               // every second
        update_clock();
        if (box_power_screen() == BOX_SCREEN_ON) tiles_tick();
    }
    if (!show) return;
    if (n % 600 == 0) usage_request_refresh();         // ask again every minute
    if (n % 300 == 0) update_usage(true);              // refresh the times left
    else update_usage(false);
}

static void apps_cb(lv_event_t *)
{
    s_page = 1;
    page_show();
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, App *app)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    ui_card(b, 28);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (app) lv_obj_add_event_cb(b, click_cb, LV_EVENT_CLICKED, app);
    else lv_obj_add_event_cb(b, apps_cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_set_style_bg_color(b, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);   // transparent would be expensive to draw
    return b;
}

void start_screen_add_tile(const char *symbol, const char *title, App *app, void (*status)(char *, size_t),
                           const char *(*icon)(void))
{
    const home_tile_t t = {symbol, title, [](void *a) { open_app(static_cast<App *>(a)); }, app, status, icon};
    tiles_add(&t);
}

// Quota as a card: rings on the left, numbers on the right; a tap opens the quota app
static void quota_card(lv_obj_t *card)
{
    ui_ring_create(&s_ring[0], card, 22 + 66, 84, 132, 13, 0, false);
    ui_ring_create(&s_ring[1], card, 22 + 66, 84, 96, 13, 1, false);
    s_card_name = label(card, ui_font(16), UI_DIM, tr("Quota"));
    lv_obj_set_pos(s_card_name, 176, 14);
    s_val[0] = label(card, ui_font(28), ui_theme()->ring[0], "");
    lv_obj_set_pos(s_val[0], 176, 38);
    s_sub[0] = label(card, ui_font(16), UI_DIM, "");
    lv_obj_set_pos(s_sub[0], 176, 72);
    s_val[1] = label(card, ui_font(20), ui_theme()->ring[1], "");
    lv_obj_set_pos(s_val[1], 176, 98);
    s_sub[1] = label(card, ui_font(16), UI_DIM, "");
    lv_obj_set_pos(s_sub[1], 176, 126);
    for (int i = 0; i < 2; i++) {
        lv_obj_set_width(s_sub[i], 240);
        lv_label_set_long_mode(s_sub[i], LV_LABEL_LONG_DOT);
    }
}

// Symbol that opens something, on a card or on the plain ground
static lv_obj_t *symbol_button(int x, int y, int w, int h, const char *symbol, int color, App *app, bool card)
{
    lv_obj_t *b = button(s_first, x, y, w, h, app);
    if (!card) {
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_outline_width(b, 0, 0);
    }
    lv_obj_t *l = label(b, ui_font(40), UI_ICON(color), symbol);
    lv_obj_center(l);
    return l;
}

// To the pages with tiles: four little ones, the fonts of the box have no such symbol
static void apps_button(int x, int y, int w, int h, bool card)
{
    lv_obj_t *b = lv_obj_get_parent(symbol_button(x, y, w, h, "", 2, nullptr, card));
    for (int i = 0; i < 4; i++) {
        lv_obj_t *q = lv_obj_create(b);
        lv_obj_remove_style_all(q);
        lv_obj_remove_flag(q, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
        lv_obj_set_size(q, 17, 17);
        lv_obj_set_style_radius(q, ui_radius(5), 0);
        lv_obj_set_style_bg_opa(q, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(q, lv_color_hex(UI_ICON(2)), 0);
        lv_obj_align(q, LV_ALIGN_CENTER, i % 2 ? 11 : -11, i / 2 ? 11 : -11);
    }
}

// Quota as a small ring, apps, settings: side by side over the whole width
static void symbol_row(int y, int h, bool card)
{
    const int n = 2 + (tiles_pages() ? 1 : 0), gap = card ? 12 : 0, w = (432 - (n - 1) * gap) / n;
    int x = 24;
    lv_obj_t *none = lv_obj_create(s_first);   // the numbers of the card have no place here
    lv_obj_remove_style_all(none);
    lv_obj_add_flag(none, LV_OBJ_FLAG_HIDDEN);
    quota_card(none);
    lv_obj_t *b = lv_obj_get_parent(symbol_button(x, y, w, h, "", 0, s_usage, card));
    ui_ring_create(&s_ring[0], b, w / 2, h / 2, 62, 8, 0, false);
    s_mini = label(b, ui_font(16), UI_FG, "");
    lv_obj_center(s_mini);
    x += w + gap;
    if (tiles_pages()) {
        apps_button(x, y, w, h, card);
        x += w + gap;
    }
    symbol_button(x, y, w, h, SYM_GEAR, 3, s_settings, card);
}

static void talk_card(int y, int w, int h, int radius, int left)
{
    s_talk = lv_obj_create(s_first);
    lv_obj_set_pos(s_talk, 24, y);
    lv_obj_set_size(s_talk, w, h);
    ui_card(s_talk, radius);
    talk_button(s_talk);
    s_symbol = label(s_talk, ui_font(40), UI_INK, "");
    lv_obj_align(s_symbol, LV_ALIGN_LEFT_MID, left, 0);
    s_word = label(s_talk, ui_font(28), UI_INK, "");
    s_word_x = left + 60;
    s_hint = label(s_talk, ui_font(16), UI_INK, "");
    lv_obj_set_size(s_hint, w - left - 60 - 8, 2 * lv_font_get_line_height(ui_font(16)));
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_DOT);
    lv_obj_align(s_hint, LV_ALIGN_LEFT_MID, left + 60, 18);
}

static lv_obj_t *word_button(int x, int y, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(s_first);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    ui_card(b, h / 2);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);   // a finger is wider than the button
    lv_obj_set_style_bg_color(b, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *l = label(b, ui_font(20), UI_FG, "");
    lv_obj_center(l);
    return l;
}

// text_h: how high it may be with a text on it
static void list_button(int x, int y, int w, int h, int text_w, int text_h)
{
    s_row = {x, y, x + w - 1, y + h - 1};
    s_text_row = {24, y, 24 + text_w - 1, y + text_h - 1};
    s_list = word_button(x, y, w, h, list_cb);
    s_go = label(lv_obj_get_parent(s_list), ui_font(16), UI_DIM, LV_SYMBOL_RIGHT);
}

static void page_tiles(void)   // the button and the list, beside them the symbols, below the quota
{
    talk_card(124, 312, 96, 28, 16);
    list_button(24, 230, 312, 52, 312, 52);
    if (tiles_pages()) {
        apps_button(348, 124, 108, 74, true);
        symbol_button(348, 208, 108, 74, SYM_GEAR, 3, s_settings, true);
    } else {
        symbol_button(348, 124, 108, 158, SYM_GEAR, 3, s_settings, true);
    }
    quota_card(button(s_first, 24, 294, 432, 168, s_usage));
    modes_create(s_first, 66, 124, s_meeting, pick);
}

static void page_clock(void)   // large clock, the button to talk, symbols
{
    s_big = label(s_first, ui_font(88), UI_FG, "--:--");
    lv_obj_align(s_big, LV_ALIGN_TOP_MID, 0, 10);
    talk_card(190, 432, 96, 48, 40);
    list_button(120, 294, 240, 52, 432, 60);
    symbol_row(366, 94, true);
    modes_create(s_first, 130, 190, s_meeting, pick);
}

static void page_ball(void)   // one large round button, small symbols below
{
    s_ball = ui_ball_create(s_first, 160);
    lv_obj_align(s_ball, LV_ALIGN_CENTER, 0, -18);   // the same distance to the switch, the list and the symbols
    talk_button(s_ball);
    list_button(120, 334, 240, 48, 432, 76);
    lv_area_move(&s_text_row, 0, -14);   // it is higher and may come closer to the button
    s_hint = label(lv_obj_get_parent(s_list), ui_font(16), UI_DIM, "");
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
    symbol_row(396, 72, false);
    modes_create(s_first, 62, 128, s_meeting, pick);
}

static void draw(void)
{
    s_theme = ui_theme();
    s_fresh = true;
    s_mini = s_big = s_talk = s_ball = s_symbol = s_word = s_hint = s_list = s_go = nullptr;
    // In Brookesia's system layer (above status bar and gesture bar)
    s_root = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, 480, 480);
    ui_set_background(s_root);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);   // catches touches while visible
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

    s_clock = label(s_root, ui_font(28), UI_FG, "--:--");
    lv_obj_set_pos(s_clock, 24, 20);
    // Status line at the top right: date, WireGuard, Wi-Fi, battery
    s_status = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_status);
    lv_obj_set_size(s_status, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_status, LV_FLEX_FLOW_ROW);
    // START, although it sits on the right: with END, a text that comes later lies left of the box and is cut off
    lv_obj_set_flex_align(s_status, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_status, 10, 0);
    lv_obj_remove_flag(s_status, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_align(s_status, LV_ALIGN_TOP_RIGHT, -24, 30);
    s_date = label(s_status, ui_font(16), UI_DIM, "");
    s_place = label(s_status, ui_font(16), UI_FG, "");
    s_wg = label(s_status, ui_font(16), UI_OK, "\xEF\x80\xA3"   /* FontAwesome lock */);
    s_wifi = label(s_status, ui_font(16), UI_FG, LV_SYMBOL_WIFI);
    s_bat = label(s_status, ui_font(16), UI_FG, "");

    s_first = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_first);
    lv_obj_set_size(s_first, 480, 480);
    lv_obj_remove_flag(s_first, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));

    if (ui_theme()->home == UI_HOME_BALL) page_ball();
    else if (ui_theme()->home == UI_HOME_CLOCK) page_clock();
    else page_tiles();
    show_look();

    tiles_create(s_root);
    s_shown_page = 0;   // page_show() turns to the right one
    header_place();
    idle_view_create(s_layer);   // beside the start screen, not in it: also covers the voice app

    server_check();
    update_clock();
    update_usage(true);
}

void start_screen_set_meeting(App *app, void (*wish)(bool record))
{
    s_meeting = app;
    s_meeting_wish = wish;
}

void start_screen_set_lists(App *app, void (*wish)(ui_look_t look))
{
    s_lists = app;
    s_lists_wish = wish;
}

void start_screen_begin(systems::phone::Phone *phone, App *voice, App *usage, App *settings)
{
    s_ctx = phone;
    s_voice = voice;
    s_usage = usage;
    s_settings = settings;
    s_layer = phone->getDisplay().getSystemScreenObject();
    draw();

    // Recognise swipes (Start C and icon grid), at the touch input
    for (lv_indev_t *i = lv_indev_get_next(nullptr); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER) {
            lv_indev_add_event_cb(i, indev_cb, LV_EVENT_ALL, nullptr);
        }
    }
    box_power_set_home_cb(go_home);
    lv_obj_add_event_cb(phone->getDisplay().getMainScreen(), main_loaded, LV_EVENT_SCREEN_LOADED, nullptr);

    lv_timer_create(timer_cb, 100, nullptr);
}

} // namespace esp_brookesia::apps
