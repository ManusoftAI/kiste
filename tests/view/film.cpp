// Films a question and its answer: the real start screen and the real voice app of the box, drawn on the PC.
// The voice engine is played by the script below. Usage: film <levels of the question, 0-100, one per frame> > frames
// (from the key on: the question, a pause, the answer; raw RGB, 480 x 480, 30 a second). Called by film.py, which also adds sound and captions.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#define private public
#define protected public
#include "VoiceApp.hpp"
#undef private
#undef protected
#include "StartScreen.hpp"
#include "usage_view.hpp"
extern "C" {
#include "voice_engine.h"
#include "cursor_target.h"
#include "box_power.h"
#include "box_battery.h"
#include "box_setup.h"
#include "box_config.h"
#include "box_lang.h"
#include "box_ui.h"
#include "tiles_view.h"
#include "modes_view.h"
#include "idle_view.h"
}
using namespace esp_brookesia;

uint32_t film_ms;
time_t film_start;
static ve_status_t now_st;
static cfg_server_t home = {"Home", "http://kiste.local:10041", "x"};

extern "C" {
const char *cfg_lang(void) { const char *l = getenv("KISTE_LANG"); return l ? l : "en"; }
const cfg_server_t *cfg_server(void) { return &home; }
const cfg_server_t *cfg_server_home(void) { return &home; }
int cfg_server_id(void) { return 1; }
int cfg_server_place(int) { return PLACE_HOME; }
bool box_wg_wanted(void) { return false; }
bool box_wg_connected(void) { return false; }
bool box_setup_active(void) { return false; }
static void (*box_home)(void);
void box_power_set_home_cb(void (*cb)(void)) { box_home = cb; }
void box_power_go_home(void) {}
void box_power_set_busy_cb(bool (*)(void)) {}
void box_power_set_hold_cb(bool (*)(void)) {}
void box_power_set_off_cb(void (*)(void)) {}
bool box_power_wake(void) { return false; }
void box_power_keep_dark(void) {}
void box_power_dim_level(int) {}
static bool resting = true;   // shows the idle picture with the logo
box_screen_t box_power_screen(void) { return resting ? BOX_SCREEN_DIM : BOX_SCREEN_ON; }
bool box_power_woke_by_key(void) { return false; }
bool box_battery_get(int *pct, int *mv, bool *chg) { *pct = 82; *mv = 4000; *chg = false; return true; }
void ve_init(void) {}
void ve_board_ready(void) {}
static int started, sent;
void ve_start_recording(void) { started++; now_st.state = VE_RECORDING; }
void ve_stop_and_send(void) { sent++; now_st.state = VE_SENDING; }
ve_state_t ve_get_state(void) { return now_st.state; }
static int cancelled;
void ve_cancel(void) { cancelled++; now_st.state = VE_IDLE; }
void ve_set_muted(bool) {}
bool ve_get_muted(void) { return false; }
void ve_get_status(ve_status_t *out) { *out = now_st; }
static bool has_new;
bool ve_has_new(void) { return has_new; }
static bool rests = true;
bool ve_resting(void) { return rests; }
static int waiting;
int ve_held(void) { return waiting; }
bool ve_busy(void) { return false; }
bool ve_answer_started(void) { return now_st.answer[0]; }
bool ve_recording(void) { return now_st.state == VE_RECORDING; }
int ve_play_level(void) { return now_st.level; }
void ve_toggle_pause(void) {}
void ve_set_foreground_cb(void (*)(void)) {}
void ve_read_late(void) {}
void ve_read_again(const char *, bool) {}
void ve_forget_shown(void) {}
bool ve_hold_awake(void) { return false; }
static ve_mode_t mode;
void ve_set_mode(ve_mode_t m) { mode = m; }
ve_mode_t ve_get_mode(void) { return mode; }
bool ve_stranger(void) { return false; }
void ve_talk_about(const char *, const char *) {}
bool ve_about(char *title, size_t) { *title = 0; return false; }
void ve_stay_back(void) {}
static const char *target = "";
bool ct_name(char *out, size_t n) { snprintf(out, n, "%s", target); return *out; }
static int computers = 1;
static bool chosen, away;
static const char *told;   // the last choice
void ct_target(ct_target_t *t)
{
    static const char *const names[] = {"Mac", "Windows", "Office", "Laptop", "Computer-in-the-shed", "Linux"};
    *t = {};
    ct_name(t->name, sizeof t->name);
    t->chosen = chosen; t->there = *target && !away; t->several = computers > 1;
    for (int i = 0; i < computers && *target; i++) if (!away || strcmp(names[i], target)) strcpy(t->names[t->n++], names[i]);
}
void ct_choose(const char *name) { static char s[24]; snprintf(s, sizeof s, "%s", name); told = s; chosen = *s; target = chosen ? s : "Mac"; }
bool ve_dictated(char *out, size_t n) { snprintf(out, n, "%s", mode == VE_DICTATE && now_st.state == VE_DONE ? now_st.answer : ""); return *out; }
bool ve_command_waiting(void) { return false; }
int cfg_tune(int) { return 20; }
}
namespace esp_brookesia::apps {
void usage_view(UsageView &v)
{
    v = {};
    v.seq = 1; v.have = true; v.n = 2;
    strcpy(v.name, "Claude");
    strcpy(v.l[0].label, "5 h"); v.l[0].used = 0.34f; snprintf(v.l[0].reset, sizeof v.l[0].reset, tr("resets in %d h %d min"), 2, 10);
    strcpy(v.l[1].label, "7 d"); v.l[1].used = 0.21f; snprintf(v.l[1].reset, sizeof v.l[1].reset, tr("resets %s %02d:%02d"), tr_day(5), 9, 0);
}
void usage_request_refresh(void) {}
void usage_server_changed(void) {}
}

static int tile_seen;   // its status is only asked while the page is in sight
static uint8_t fb[480 * 480 * 4];

static void run_for(int ms) { for (const uint32_t end = film_ms + ms; film_ms < end; film_ms++) lv_timer_handler(); }

static bool still(const char *design, const char *what)
{
    lv_refr_now(NULL);
    char name[80];
    snprintf(name, sizeof(name), "%s-%s.ppm", design, what);
    FILE *f = fopen(name, "wb");
    fprintf(f, "P6 480 480 255\n");
    int lit = 0;
    for (int i = 0; i < 480 * 480; i++) {
        const uint8_t rgb[] = {fb[i * 4 + 2], fb[i * 4 + 1], fb[i * 4]};
        fwrite(rgb, 1, 3, f);
        lit += rgb[0] > 90 || rgb[1] > 90 || rgb[2] > 90;
    }
    fclose(f);
    if (lit < 400) fprintf(stderr, "%s: black\n", name);
    return lit >= 400;
}

// Finger on the button of the start screen: tap, hold, swipe, and an answer that waits
static struct { int x, y; bool down; } finger;
static int wished, listed = -1;
static bool touches(systems::phone::Phone &phone, apps::VoiceApp *voice)
{
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, [](lv_indev_t *, lv_indev_data_t *d) {
        d->point.x = finger.x; d->point.y = finger.y;
        d->state = finger.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    });
    apps::start_screen_begin(&phone, voice, voice, voice);   // again: it looks for touch inputs only once
    resting = false;
    run_for(500);
    bool ok = true;
    auto test = [&](const char *what, int ms, int dx, bool waits, int want_start, int want_sent, key_state_t want_key) {
        phone.manager.active = nullptr;
        voice->_key = {}; now_st = {}; started = sent = 0; has_new = waits;
        run_for(300);
        for (int t = 0; t <= ms; t += 20) { finger = {200 + dx * t / ms, 208, true}; run_for(20); if (t == 500 && !dx) { phone.manager.active = voice; voice->run(); } }
        finger.down = false;
        run_for(300);
        const bool good = started == want_start && sent == want_sent && voice->_key.state == want_key;
        fprintf(stderr, "%s: started %d, sent %d%s\n", what, started, sent, good ? "" : "  WRONG");
        ok &= good;
        if (voice->_timer) { voice->close(); lv_obj_clean(lv_screen_active()); }
    };
    test("tap", 100, 0, false, 1, 0, KEY_LATCHED);
    test("hold", 2000, 0, false, 1, 1, KEY_IDLE);
    auto is = [&](const char *what, bool good) { fprintf(stderr, "%s%s\n", what, good ? "" : "  WRONG"); ok &= good; };
    auto tap = [&](int x, int y) { finger = {x, y, true}; run_for(80); finger.down = false; run_for(300); };
    test("swipe", 200, -150, false, 0, 0, KEY_IDLE);
    is("the first swipe leads to dictation", mode == VE_DICTATE);
    test("tap, dictation", 100, 0, false, 1, 0, KEY_LATCHED);
    test("slow swipe", 900, -150, false, 0, 0, KEY_IDLE);
    is("the second one to the meetings, the key asks", mode == VE_ASK);
    test("tap, meeting", 100, 0, false, 0, 0, KEY_IDLE);
    is("it was asked to record", wished == 1);
    test("swipe back", 200, 150, false, 0, 0, KEY_IDLE);
    is("back at dictation", mode == VE_DICTATE);
    phone.manager.active = nullptr;
    target = "";
    run_for(1200);
    tap(240, 358);
    is("the list of the dictations", listed == UI_DICTATION);
    phone.manager.active = nullptr;
    computers = 1; target = "Mac"; started = 0;
    run_for(1200);
    tap(240, 86);
    is("only one computer: nothing to choose", !modes_choosing() && !told);
    computers = 2;
    run_for(1200);
    tap(240, 86);
    is("several: a tap on the switch opens them", modes_choosing() && !told);
    tap(240, 260);   // Auto, Mac, Windows
    is("and one is chosen", !modes_choosing() && told && !strcmp(told, "Windows") && !started && mode == VE_DICTATE);
    tap(240, 86);
    away = true;
    run_for(1200);
    is("it stays open when one goes away", modes_choosing());
    tap(240, 150);
    is("and back to the one used last", !modes_choosing() && !strcmp(told, "") && !started);
    away = false; told = nullptr;
    tap(240, 86);
    computers = 1;
    run_for(1200);
    is("nothing to choose any more: it closes", !modes_choosing());
    tap(240, 86);
    tap(240, 86);
    is("nor does it open", !modes_choosing() && !told);
    now_st = {}; now_st.state = VE_DONE; now_st.mode = VE_DICTATE; listed = -1;
    strcpy(now_st.answer, "The fence gets a new colour in March, a dark green one, before the guests come");
    run_for(1200);
    tap(60, 366);
    is("what was just dictated leads to the list", listed == UI_DICTATION && !started);
    now_st = {}; chosen = false; told = nullptr;
    target = "";
    phone.manager.active = nullptr;
    run_for(300);
    tap(90, 86);
    is("the switch: ask", mode == VE_ASK);
    auto seen = [&] { tile_seen = 0; run_for(1500); return tile_seen > 0; };
    is("the tiles are out of sight", !seen());
    tap(240, 432);
    is("the symbol in the middle leads to them", seen() && !started);
    finger = {100, 250, true}; run_for(40); finger.x = 300; run_for(40); finger.down = false; run_for(300);
    is("a swipe leads back", !seen() && mode == VE_ASK);
    waiting = 2; listed = -1;
    run_for(1200);
    tap(240, 380);
    is("answers that wait stand on the button for the list", listed == UI_ASK && !started);
    waiting = 0;
    phone.manager.active = nullptr;
    run_for(1200);
    tap(90, 86);
    tap(120, 195);
    is("behind it: the kids mode", mode == VE_KIDS);
    tap(90, 86);
    started = 0;
    tap(240, 260);
    is("a tap beside the choice only closes it", mode == VE_KIDS && !started);
    test("tap, kids", 100, 0, false, 1, 0, KEY_LATCHED);
    phone.manager.active = nullptr;
    run_for(300);
    tap(90, 86);
    tap(120, 140);
    is("and out of it again", mode == VE_ASK);
    // A finger is wider than the switch: a bit below or above it is still meant for it, in every design. The glow of the button is not the button
    for (int i = 0; const ui_theme_t *t = ui_theme_at(i); i++) {
        ui_theme_use(t->id);
        run_for(500);
        const int top = t->home == UI_HOME_BALL ? 62 : t->home == UI_HOME_CLOCK ? 130 : 66;
        for (int y : {top - 14, top + 24, top + 56}) {
            mode = VE_ASK; started = 0; wished = 0;
            run_for(300);
            tap(240, y);
            char what[80];
            snprintf(what, sizeof(what), "%s: a tap at %d reaches the switch, mode %d, started %d", t->id, y - top, mode, started);
            is(what, mode == VE_DICTATE && !started);
        }
    }
    ui_theme_use(NULL);
    mode = VE_ASK; started = 0;
    run_for(500);
    auto pressed_at = [&](int x, int y) {   // does the button feel it?
        lv_point_t p = {x, y};
        for (lv_obj_t *o = lv_indev_search_obj(phone.getDisplay().getSystemScreenObject(), &p); o; o = lv_obj_get_parent(o))
            if (lv_obj_check_type(o, &lv_image_class)) return true;
        return false;
    };
    is("the round button feels a finger up to its edge", pressed_at(240, 222) && pressed_at(240, 146) && pressed_at(164, 222));
    is("but not in its glow", !pressed_at(152, 222) && !pressed_at(240, 134) && !pressed_at(240, 310));
    test("tap, an answer waits", 100, 0, true, 0, 0, KEY_IDLE);
    test("tap", 100, 0, false, 1, 0, KEY_LATCHED);   // and then away with the left key
    cancelled = 0;
    voice->drop_recording();
    const bool gone = cancelled == 1 && sent == 0 && voice->_key.state == KEY_IDLE;
    fprintf(stderr, "left while recording: dropped %d%s\n", cancelled, gone ? "" : "  WRONG");
    ok &= gone;
    // Dimmed after reading out: the idle picture also covers the voice app, and the first touch only takes it away
    auto idle = [&](const char *what, bool want) {
        const bool good = idle_view_visible() == want;
        fprintf(stderr, "%s: idle picture %d%s\n", what, idle_view_visible(), good ? "" : "  WRONG");
        ok &= good;
    };
    phone.manager.active = voice; voice->_key = {}; now_st = {}; now_st.state = VE_DONE; has_new = false; started = 0;
    voice->run();
    run_for(300);
    idle("voice app, bright", false);
    resting = true;
    rests = false;
    run_for(300);
    idle("voice app, dimmed while waiting", false);
    rests = true;
    run_for(300);
    idle("voice app, dimmed", true);
    ok &= still("touch", "idle");
    finger = {240, 208, true};
    run_for(40);
    resting = false;   // the touch switches the light on, so LVGL has read it before
    run_for(300);
    idle("finger still down", true);
    finger.down = false;
    run_for(300);
    idle("released", false);
    ok &= started == 0;
    if (started) fprintf(stderr, "the touch reached the button below  WRONG\n");
    phone.manager.active = nullptr;
    voice->close();
    lv_obj_clean(lv_screen_active());
    static systems::base::App other("", nullptr, true, false, false);
    phone.manager.active = &other;   // settings and others stay readable
    resting = true;
    run_for(300);
    idle("another app, dimmed", false);
    phone.manager.active = nullptr;
    run_for(300);
    idle("start screen, dimmed", true);
    resting = false;
    run_for(300);
    // A long answer goes along with the voice. The last part alone is higher than the display
    phone.manager.active = voice; voice->_key = {}; now_st = {}; now_st.state = VE_SPEAKING; now_st.seq = 1;
    snprintf(now_st.transcript, sizeof now_st.transcript, "Was steht in meiner Notiz zum Gartenhaus?");
    voice->run();
    auto at = [&] { return (int)lv_obj_get_scroll_y(voice->_box); };
    auto top = [&](int para) { lv_area_t a, b; lv_obj_get_coords(voice->_paras[para], &a); lv_obj_get_coords(voice->_box, &b); return (int)(a.y1 - b.y1); };
    const char *sentence = "In deiner Notiz vom M\xC3\xA4rz steht: dieses Wochenende, ganz sicher.";
    auto part = [&](int sentences) {
        if (now_st.answer[0]) strcat(now_st.answer, "\n");
        for (int i = 0; i < sentences; i++) { if (i) strcat(now_st.answer, " "); strcat(now_st.answer, sentence); }
        now_st.seq++;
    };
    part(1); run_for(1000);
    const int view = lv_obj_get_height(voice->_box);
    is("a short answer stays where it is", at() == 0);
    run_for(3000); part(3); run_for(1000);
    is("the second part is in sight from its beginning", top(1) >= 0 && top(1) < view / 2);
    run_for(11000); part(9);
    const int third = voice->_para_cnt;   // the part before was one paragraph
    run_for(1000);
    is("the beginning of a very long part", third == 2 && top(2) >= 0 && top(2) < view / 2);
    ok &= still("touch", "reading");
    run_for(17000);
    const int middle = at();
    now_st.paused = true; now_st.seq++; run_for(5000);
    is("a pause stops the text, too", at() - middle < 40);
    now_st.paused = false; now_st.seq++; run_for(25000);
    is("its end", at() > middle + 100 && lv_obj_get_scroll_bottom(voice->_box) <= 30);
    finger = {240, 100, true}; run_for(60);
    for (int y = 100; y <= 330; y += 10) { finger.y = y; run_for(20); }
    finger.down = false; run_for(1500);
    const int mine = at();
    part(2); run_for(1500);
    is("scrolled by hand: it stays there", mine < middle + 200 && at() == mine);
    now_st = {}; now_st.state = VE_DONE; now_st.muted = true; now_st.seq = 99;
    part(1); part(9); run_for(1000);
    is("muted, it is read from the beginning", at() == 0);
    voice->close();
    lv_obj_clean(lv_screen_active());
    phone.manager.active = nullptr;
    now_st = {};
    run_for(300);
    return ok;
}

// Every design with every look of the start screen and the voice app: film --stills [design.json ...]
static int stills(systems::phone::Phone &phone, apps::VoiceApp *voice, int n, char **files)
{
    bool ok = true;
    const bool looks = getenv("KISTE_LOOKS");   // more pictures: not only asking
    for (int i = 0; i < n; i++) {
        static char text[8192];
        FILE *f = fopen(files[i], "rb");
        text[f ? fread(text, 1, sizeof(text) - 1, f) : 0] = 0;
        if (f) fclose(f);
        if (const char *wrong = ui_theme_add(text)) { fprintf(stderr, "%s: %s\n", files[i], wrong); ok = false; }
    }
    const bool de = !strcmp(cfg_lang(), "de");
    const char *q = de ? "Habe ich das Gartenhaus jemals fertig gebaut?" : "Did I ever finish the garden shed?";
    const char *a = de ? "In deiner Notiz vom März steht: dieses Wochenende, ganz sicher. In denen vom April, Mai und Juni auch."
                       : "Your note from March says: this weekend, for sure. So do the ones from April, May and June.";
    for (int i = 0; const ui_theme_t *t = ui_theme_at(i); i++) {
        ui_theme_use(t->id);
        resting = true;
        run_for(400);
        ok &= still(t->id, "0idle");
        resting = false;
        snprintf(now_st.answer, sizeof now_st.answer, "%s", a);   // something to read again
        run_for(1500);
        ok &= still(t->id, "1home");
        now_st = {};
        if (looks) {   // the other ones of the switch
            waiting = 2;
            run_for(1500);
            ok &= still(t->id, "1news");
            waiting = 0;
            lv_point_t apps = {240, 432};
            if (t->home == UI_HOME_TILES) apps = {402, 161};
            lv_obj_send_event(lv_indev_search_obj(phone.getDisplay().getSystemScreenObject(), &apps), LV_EVENT_CLICKED, NULL);
            run_for(300);
            ok &= still(t->id, "1apps");
            box_home();   // the left key
            run_for(300);
            static const struct { ui_look_t look; const char *name; } others[] = {{UI_KIDS, "1kids"}, {UI_DICTATION, "1dictate"}, {UI_MEETING, "1meeting"}, {UI_ASK, "1x"}};
            for (auto &o : others) {
                apps::start_screen_pick(o.look);
                if (o.look == UI_ASK) modes_choose(true);
                if (o.look == UI_DICTATION) {
                    target = "Mac";
                    run_for(1500);
                    ok &= still(t->id, "1goes");
                    computers = 2; target = "Windows"; chosen = true;
                    run_for(1500);
                    modes_choose(true);
                    ok &= still(t->id, "1choose");
                    modes_choose(false);
                    now_st.state = VE_DONE;
                    snprintf(now_st.answer, sizeof now_st.answer, "%s", de ? "Der Zaun soll im M\xC3\xA4rz neu gestrichen werden, und zwar in Dunkelgr\xC3\xBCn, bevor die G\xC3\xA4ste kommen, also sp\xC3\xA4testens bis Ostern."
                        : "The fence gets a new colour in March, a dark green one, before the guests come, so by Easter at the latest, if the weather plays along.");
                    run_for(1500);
                    ok &= still(t->id, "1text");
                    now_st = {};
                    away = true;
                    run_for(1500);
                    ok &= still(t->id, "1away");
                    computers = 6; target = "Computer-in-the-shed-2";
                    run_for(1500);
                    modes_choose(true);
                    ok &= still(t->id, "1many");
                    modes_choose(false);
                    target = ""; chosen = away = false; computers = 1;
                    run_for(1500);
                }
                run_for(300);
                ok &= still(t->id, o.look == UI_ASK ? "1ways" : o.name);
            }
            modes_choose(false);
        }
        auto look = [&](const char *name, ve_state_t s, const char *question, const char *answer) {
            now_st.state = s; now_st.seq++;
            snprintf(now_st.transcript, sizeof now_st.transcript, "%s", question);
            snprintf(now_st.answer, sizeof now_st.answer, "%s", answer);
            run_for(1000);
            ok &= still(t->id, name);
        };
        phone.manager.active = voice;
        now_st = {};
        voice->run();
        look("2ready", VE_IDLE, "", "");
        now_st.level = 75; now_st.rec_ms = 3000;
        look("3listen", VE_RECORDING, "", "");
        look("4think", VE_THINKING, q, "");
        look("5speak", VE_SPEAKING, q, a);
        look("5more", VE_THINKING, q, a);
        now_st.level = 0; now_st.held = 2; now_st.bat_low = true;
        std::string lines;
        for (int k = 0; k < 6; k++) lines += std::string(a) + "\n";
        look("6done", VE_DONE, q, lines.c_str());
        snprintf(now_st.error, sizeof now_st.error, "%s", tr(VE_ERR_LATER)); now_st.held = 0; now_st.bat_low = false;
        look("7error", VE_ERROR, "", "");
        now_st = {}; now_st.late = now_st.hidden = true;
        look("8late", VE_DONE, "", "");
        now_st = {};
        if (looks) {
            static const struct { ve_mode_t mode; const char *name; } others[] = {{VE_KIDS, "9kids"}, {VE_DICTATE, "9dictate"}};
            for (auto &o : others) {
                now_st = {}; now_st.seq = 100 + o.mode; mode = now_st.mode = o.mode; now_st.level = 75; now_st.rec_ms = 3000;
                target = o.mode == VE_DICTATE ? "Mac" : "";
                look(o.name, VE_RECORDING, "", "");
            }
            now_st.level = 0; now_st.inserted = true;
            look("9inserted", VE_DONE, "", a);
            mode = VE_ASK;
            now_st = {};
        }
        voice->close();
        lv_obj_clean(lv_screen_active());   // Brookesia does that
        phone.manager.active = nullptr;
    }
    ui_theme_use(NULL);
    now_st = {};
    ok &= touches(phone, voice);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    // film <question> <answer part 1> <answer part 2> <frames: wake key send think say1 say2 done home end> <levels ...>
    const bool only_stills = argc > 1 && strcmp(argv[1], "--stills") == 0;
    if (argc < 13 && !only_stills) return 2;
    int from = 0, at[8] = {};
    if (!only_stills) from = atoi(argv[4]);
    for (int i = 0; !only_stills && i < 8; i++) at[i] = atoi(argv[5 + i]);
    std::vector<int> level;
    for (int i = 13; i < argc; i++) level.push_back(atoi(argv[i]));
    setenv("TZ", "UTC", 1);
    tm day = {};
    day.tm_year = 126; day.tm_mon = 9; day.tm_mday = 8; day.tm_hour = 17; day.tm_min = 42;
    film_start = mktime(&day);

    lv_init();
    lv_tick_set_cb([]() -> uint32_t { return film_ms; });
    lv_display_t *d = lv_display_create(480, 480);
    lv_display_set_flush_cb(d, [](lv_display_t *x, const lv_area_t *, uint8_t *) { lv_display_flush_ready(x); });
    lv_display_set_buffers(d, fb, NULL, sizeof fb, LV_DISPLAY_RENDER_MODE_DIRECT);

    static systems::phone::Phone phone;
    phone.display.system = lv_layer_top();
    phone.display.main = lv_screen_active();
    auto *voice = apps::VoiceApp::requestInstance();
    apps::start_screen_add_tile(LV_SYMBOL_HOME, "Server", voice, [](char *o, size_t n) { tile_seen++; snprintf(o, n, "Home\n%s", tr("reachable")); },
                                []() -> const char * { return ui_place_symbol(1); });
    apps::start_screen_set_meeting(voice, [](bool record) { wished = record ? 1 : 2; });
    apps::start_screen_set_lists(voice, [](ui_look_t look) { listed = look; });
    apps::start_screen_begin(&phone, voice, voice, voice);
    if (only_stills) return stills(phone, voice, argc - 2, argv + 2);

    auto to = [](ve_state_t s) { now_st.state = s; now_st.seq++; };
    for (; film_ms < 500; film_ms++) lv_timer_handler();   // until the idle picture is there
    for (int f = 0; f < at[7]; f++) {
        if (f == from) resting = false;
        if (f == at[0]) {
            phone.manager.active = voice;
            to(VE_RECORDING);
            voice->_key.state = KEY_PRESSED;
            voice->_key.at = film_ms;
            voice->run();
        }
        if (now_st.state == VE_RECORDING && f < at[1]) {
            now_st.rec_ms = (f - at[0]) * 1000 / 30;
            now_st.level = f - at[0] < (int)level.size() ? level[f - at[0]] : 0;
            now_st.seq++;
        }
        if (now_st.state == VE_SPEAKING) now_st.level = f - at[0] < (int)level.size() ? level[f - at[0]] : 0;
        if (f == at[1]) { voice->_key = {}; to(VE_SENDING); }
        if (f == at[2]) { snprintf(now_st.transcript, sizeof now_st.transcript, "%s", argv[1]); to(VE_THINKING); }
        if (f == at[3]) { snprintf(now_st.answer, sizeof now_st.answer, "%s", argv[2]); to(VE_SPEAKING); }
        if (f == at[4]) { strcat(now_st.answer, " "); strcat(now_st.answer, argv[3]); now_st.seq++; }
        if (f == at[5]) to(VE_DONE);
        if (f == at[6]) { voice->close(); phone.manager.active = nullptr; to(VE_IDLE); }
        for (const uint32_t end = 500 + (uint32_t)((f + 1) * 1000LL / 30); film_ms < end; film_ms++) lv_timer_handler();
        lv_refr_now(NULL);
        static uint8_t rgb[480 * 480 * 3];
        for (int i = 0; i < 480 * 480; i++) { rgb[i * 3] = fb[i * 4 + 2]; rgb[i * 3 + 1] = fb[i * 4 + 1]; rgb[i * 3 + 2] = fb[i * 4]; }
        fwrite(rgb, 1, sizeof rgb, stdout);
    }
    return 0;
}
