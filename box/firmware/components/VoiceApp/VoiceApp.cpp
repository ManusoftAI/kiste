// Voice app for the box (Brookesia). Flow/network/audio are in voice_engine.c.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include "box_lang.h"
#include <cstring>
#include "lvgl.h"
#include "esp_brookesia.hpp"
#include "driver/gpio.h"
#include "esp_lv_adapter.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "bsp_board_extra.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifdef ESP_UTILS_LOG_TAG
#   undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "BS:Voice"
#include "esp_lib_utils.h"
#include "VoiceApp.hpp"
#include "voice_engine.h"
#include "cursor_target.h"
#include "box_power.h"
#include "box_setup.h"
#include "box_config.h"
#include "box_ui.h"
#include <initializer_list>

#define APP_NAME tr("Talk")

LV_IMG_DECLARE(img_app_voice);
#define BAR_Y 376                 // bar below the answer: pause, wave, sound
#define BAR_H 80
#define TICK_MS 100
#define READ_MS 67                // for one letter: the voices speak about 15 a second

namespace esp_brookesia::apps {

static constexpr gpio_num_t KEY_GPIO = GPIO_NUM_18;
static constexpr gpio_num_t HOME_GPIO = GPIO_NUM_0;   // left key (BOOT): back to the home screen

VoiceApp *VoiceApp::_instance = nullptr;

static portMUX_TYPE s_key_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void do_key(key_action_t act)
{
    switch (act) {
    case KEY_START: ve_start_recording(); break;
    case KEY_SEND: ve_stop_and_send(); break;
    case KEY_CANCEL: ve_cancel(); break;
    default: break;
    }
}

VoiceApp *VoiceApp::requestInstance()
{
    if (_instance == nullptr) {
        _instance = new VoiceApp();
    }
    return _instance;
}

VoiceApp::VoiceApp() : App(APP_NAME, &img_app_voice, true, false, false) {}

VoiceApp::~VoiceApp() {}

bool VoiceApp::init(void)
{
    ve_init();
    ve_board_ready();   // the app is only initialised after the display has started (also with the early start by talk key)
    ve_set_foreground_cb(foreground);
    box_power_set_busy_cb([] { return ve_busy() || box_setup_active(); });   // the display stays bright during recording/answer
    box_power_set_off_cb(ve_forget_shown);   // do not leave answers there for others
    box_power_set_hold_cb(ve_hold_awake);   // saved recordings: stay awake in the dark up to 5 min before deep sleep
    return true;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_hex(color), LV_PART_MAIN);
    lv_label_set_text(l, text);
    return l;
}

// Without a card of its own; the bar and the corner have their own ground
static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, void *arg, lv_obj_t **symbol)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, arg);
    *symbol = label(b, ui_font(28), UI_FG, "");
    lv_obj_center(*symbol);
    return b;
}

static void show(lv_obj_t *o, bool yes)
{
    if (yes == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (yes) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// Four looks, see setView(): the large button (ready, done, error), the wave while listening, thinking with the
// question, and the text of the answer with a bar below it.
bool VoiceApp::run(void)
{
    lv_obj_t *screen = lv_scr_act();
    ui_set_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    _view = -1;

    // Second key, invisible: lies under the button or the wave. It stays the same object from the press to the release,
    // whatever is drawn on top of it in between.
    _circle = lv_obj_create(screen);
    lv_obj_remove_style_all(_circle);
    lv_obj_remove_flag(_circle, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_circle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(_circle, circleCb, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(_circle, circleCb, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(_circle, circleCb, LV_EVENT_PRESS_LOST, this);   // finger slipped away: counts as released

    _icon = ui_ball_create(screen, 160);
    lv_obj_remove_flag(_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(_icon, LV_ALIGN_CENTER, 0, -32);   // as on the start page
    _wave = ui_wave_create(screen, 340, 150, true, false);
    lv_obj_align(_wave, LV_ALIGN_CENTER, 0, 22);
    _think = ui_think_create(screen);
    lv_obj_align(_think, LV_ALIGN_CENTER, 0, 90);

    _state = label(screen, ui_font(28), UI_FG, "");
    lv_obj_set_width(_state, 432);
    lv_obj_set_style_text_align(_state, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    _hint = label(screen, ui_font(16), UI_DIM, "");
    lv_obj_set_width(_hint, 432);
    lv_obj_set_style_text_align(_hint, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    _place = label(screen, ui_font(20), UI_DIM, "");
    lv_obj_set_size(_place, 290, lv_font_get_line_height(ui_font(20)));   // not under the sound in the corner
    lv_label_set_long_mode(_place, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(_place, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(_place, LV_ALIGN_TOP_MID, 0, 8);

    // Text of the conversation: recognised question (grey) + answer, can be scrolled
    _box = lv_obj_create(screen);
    lv_obj_remove_style_all(_box);
    lv_obj_add_flag(_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(_box, 10, LV_PART_MAIN);
    lv_obj_set_scroll_dir(_box, LV_DIR_VER);
    lv_obj_add_event_cb(_box, [](lv_event_t *e) {
        if (lv_indev_active()) static_cast<VoiceApp *>(lv_event_get_user_data(e))->_by_hand = true;
    }, LV_EVENT_SCROLL_BEGIN, this);
    lv_obj_add_event_cb(_box, boxCb, LV_EVENT_CLICKED, this);   // answer to a saved question: read it out
    _transcript = label(_box, ui_font(20), UI_DIM, "");
    lv_obj_set_width(_transcript, lv_pct(100));
    lv_label_set_long_mode(_transcript, LV_LABEL_LONG_WRAP);
    _answer_box = lv_obj_create(_box);
    lv_obj_remove_style_all(_answer_box);
    lv_obj_set_size(_answer_box, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(_answer_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(_answer_box, 6, LV_PART_MAIN);
    lv_obj_remove_flag(_answer_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(_answer_box, LV_OBJ_FLAG_EVENT_BUBBLE);

    _bar = lv_obj_create(screen);
    lv_obj_set_size(_bar, 424, BAR_H);
    lv_obj_set_pos(_bar, 28, BAR_Y);
    ui_card(_bar, BAR_H / 2);
    lv_obj_remove_flag(_bar, LV_OBJ_FLAG_CLICKABLE);   // the middle is the second key below it
    _pause = key(_bar, 0, 0, 100, BAR_H, pauseCb, this, &_pause_label);
    _bar_wave = ui_wave_create(_bar, 200, 50, false, true);
    lv_obj_center(_bar_wave);
    _bar_more = ui_more_create(_bar);
    lv_obj_center(_bar_more);
    _bar_mic = lv_obj_create(_bar);   // looks like the large button: it is over, your turn. The key below it takes the touch
    lv_obj_remove_style_all(_bar_mic);
    lv_obj_remove_flag(_bar_mic, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_size(_bar_mic, 200, 56);
    lv_obj_set_style_radius(_bar_mic, ui_theme()->round ? 28 : 0, LV_PART_MAIN);
    lv_obj_center(_bar_mic);
    lv_obj_center(label(_bar_mic, ui_font(28), UI_INK, ""));
    lv_obj_t *mute = key(_bar, 324, 0, 100, BAR_H, muteCb, this, &_mute_label);
    (void)mute;
    _corner = key(screen, 390, 6, 84, 72, muteCb, this, &_corner_label);   // the same without the bar
    updateMute();

    _para_cnt = 0;
    _shown_hash = 0;
    _length = 0;
    _new_ms = 0;
    _by_hand = false;

    _seen_seq = UINT32_MAX;
    refresh(true);
    _timer = lv_timer_create(timerCb, TICK_MS, this);
    return _timer != nullptr;
}

bool VoiceApp::back(void)
{
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

void VoiceApp::drop_recording(void)
{
    _finger = false;
    const bool rec = ve_recording();
    portENTER_CRITICAL(&s_key_lock);
    const key_action_t act = key_app_closed(&_key, rec);
    portEXIT_CRITICAL(&s_key_lock);
    do_key(act);
    ve_talk_about(nullptr, nullptr);
}

bool VoiceApp::close(void)
{
    if (_timer) {
        lv_timer_delete(_timer);
        _timer = nullptr;
    }
    _from = -1;
    drop_recording();   // an answer goes on to its end in the background
    _circle = _icon = _wave = _think = _state = _hint = _box = _transcript = _answer_box = _bar = _bar_wave = _bar_more = _bar_mic = nullptr;
    _mute_label = _corner = _corner_label = _pause = _pause_label = _place = nullptr;
    for (auto &p : _paras) {
        p = nullptr;
    }
    _para_cnt = 0;
    return true;
}

// ------------------------------------------------------------------ key logic

void VoiceApp::keyDown(void)
{
    const bool rec = ve_recording();
    portENTER_CRITICAL(&s_key_lock);
    const key_action_t act = key_down(&_key, now_ms(), rec);
    portEXIT_CRITICAL(&s_key_lock);
    do_key(act);
}

void VoiceApp::keyUp(void)
{
    portENTER_CRITICAL(&s_key_lock);
    const key_action_t act = key_up(&_key, now_ms());
    portEXIT_CRITICAL(&s_key_lock);
    do_key(act);
}

void VoiceApp::talk(bool held)
{
    VoiceApp *self = _instance;
    const ve_state_t state = ve_get_state();
    if (!self || ve_recording() || ve_has_new() || state == VE_SENDING || state == VE_THINKING || state == VE_SPEAKING) return;
    self->keyDown();
    self->_finger = held;
    if (!held) self->keyUp();
}

void VoiceApp::circleCb(lv_event_t *e)
{
    auto *self = static_cast<VoiceApp *>(lv_event_get_user_data(e));
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        self->keyDown();
    } else {
        self->keyUp();
    }
}

void VoiceApp::muteCb(lv_event_t *e)
{
    auto *self = static_cast<VoiceApp *>(lv_event_get_user_data(e));
    ve_set_muted(!ve_get_muted());
    self->updateMute();
}

void VoiceApp::boxCb(lv_event_t *)
{
    ve_read_late();   // only does something if such an answer is shown
}

void VoiceApp::pauseCb(lv_event_t *)
{
    ve_toggle_pause();
}

void VoiceApp::updatePause(bool paused)
{
    if (!_pause) {
        return;
    }
    lv_label_set_text(_pause_label, paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    lv_obj_set_style_text_color(_pause_label, lv_color_hex(paused ? UI_WARN : UI_FG), LV_PART_MAIN);
}

void VoiceApp::foreground(void)
{
    box_power_wake();
    VoiceApp *self = _instance;
    if (self && esp_lv_adapter_lock(-1) == ESP_OK) {
        self->openSelf();
        esp_lv_adapter_unlock();
    }
}

void VoiceApp::updateMute(void)
{
    if (!_mute_label) {
        return;
    }
    bool muted = ve_get_muted();
    for (lv_obj_t *l : {_mute_label, _corner_label}) {
        lv_label_set_text(l, muted ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX);
        lv_obj_set_style_text_color(l, lv_color_hex(muted ? UI_WARN : UI_FG), LV_PART_MAIN);
    }
}

// ------------------------------------------------------------------ Display

void VoiceApp::timerCb(lv_timer_t *timer)
{
    auto *self = static_cast<VoiceApp *>(lv_timer_get_user_data(timer));
    if (self->_finger) {   // it went down on another screen, so no button here hears of the release
        bool down = false;
        for (lv_indev_t *i = lv_indev_get_next(nullptr); i; i = lv_indev_get_next(i)) {
            down |= lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED;
        }
        if (!down) {
            self->_finger = false;
            self->keyUp();
        }
    }
    self->refresh(false);
}

void VoiceApp::refresh(bool force)
{
    if (!_state) {
        return;
    }
    static ve_status_t st;
    ve_get_status(&st);
    bool recording = st.state == VE_RECORDING;
    // The engine ended the recording (maximum length, error): reset the state of the key.
    // Not right after the press, the engine may not have started the recording yet.
    const bool rec_now = ve_recording();
    portENTER_CRITICAL(&s_key_lock);
    key_sync(&_key, now_ms(), rec_now);
    const key_logic_t key = _key;
    portEXIT_CRITICAL(&s_key_lock);
    ui_wave_level(_wave, recording ? st.level : 0);
    ui_wave_level(_bar_wave, ve_play_level());
    if (st.state == VE_SPEAKING && !st.paused && _new_ms && !force) {
        _read_ms += TICK_MS;
        follow();
    }
    static char target[24];   // the computer the text goes to, "" = only to the list
    char goes[sizeof(target)] = "";
    // Not for a text that has stayed in the list, or a recording that still waits on the card
    const bool leaves = st.state == VE_DONE ? st.inserted : st.state != VE_ERROR && st.state != VE_SAVED;
    if (leaves && (st.state == VE_IDLE ? ve_get_mode() : st.mode) == VE_DICTATE) ct_name(goes, sizeof(goes));
    if (strcmp(goes, target) != 0) {
        strcpy(target, goes);
        force = true;
    }
    if (!force && st.seq == _seen_seq && !(recording && key.state == KEY_PRESSED)) {
        return;
    }
    _seen_seq = st.seq;

    char state[160];
    const char *hint = "";
    const bool idle = st.state == VE_IDLE || st.state == VE_ERROR || st.state == VE_SAVED;
    const ve_mode_t mode = idle ? ve_get_mode() : st.mode;
    switch (st.state) {
    case VE_IDLE:
        snprintf(state, sizeof(state), tr("Ready"));
        break;
    case VE_RECORDING:
        snprintf(state, sizeof(state), "%s\n%lu:%02lu", ui_theme()->commands ? "> listen_" : tr("Listening"), (unsigned long)(st.rec_ms / 60000),
                 (unsigned long)(st.rec_ms / 1000 % 60));
        if (key.state == KEY_LATCHED) {
            hint = tr("Press shortly to send");
        } else if (key.state == KEY_PRESSED && now_ms() - key.at >= KEY_HOLD_MS) {
            hint = tr("Release to send");
        } else {
            hint = "";
        }
        break;
    case VE_SENDING:
        snprintf(state, sizeof(state), st.wait_net ? tr("Waiting for Wi-Fi …") : tr("Sending …"));
        if (st.wait_net && st.queued > 0) hint = tr("The recording is saved");
        break;
    case VE_THINKING:
        snprintf(state, sizeof(state), st.replay || st.again ? tr("Getting the answer …") : ui_theme()->think == UI_THINK_NET ? tr("Neurons firing …") : tr("Thinking …"));
        hint = st.replay ? tr("Missed answer") : "";
        if (mode == VE_DICTATE) {
            snprintf(state, sizeof(state), tr("Writing it down …"));
            hint = "";
        }
        break;
    case VE_SPEAKING:
        snprintf(state, sizeof(state), st.muted ? tr("Answer") : st.paused ? tr("Paused") : tr("Talking …"));
        hint = st.replay ? tr("Missed answer") : "";
        break;
    case VE_DONE:
        if (st.late) {
            snprintf(state, sizeof(state), st.hidden ? tr("New answer") : tr("Answer to a saved question"));
            hint = !st.muted ? tr("Tap to hear it") : st.hidden ? tr("Tap below to show it") : "";   // nothing else shows that one can tap there
        } else {
            snprintf(state, sizeof(state), tr("Done"));
            if (mode == VE_DICTATE) hint = st.changed ? (st.inserted ? tr("Changed on the computer") : tr("Nothing was changed"))
                                                    : st.inserted ? tr("Inserted on the computer") : tr("It is with your dictations");
        }
        break;
    case VE_ERROR:
        snprintf(state, sizeof(state), "%s", st.error);
        hint = strcmp(st.error, tr(VE_ERR_LATER)) == 0 ? tr("It will be fetched by itself") : tr("Press the key and ask again");
        break;
    case VE_SAVED:
        snprintf(state, sizeof(state), tr("Saved"));
        hint = tr("Will be sent when the Kiste\nis awake and connected");
        break;
    }
    const int place = cfg_server_place(cfg_server_id());
    static char about[128];
    const bool topic = ve_about(about, sizeof(about) - 8);
    if (!topic && mode != VE_ASK) strlcpy(about, mode == VE_KIDS ? tr("Kids") : tr("Dictate"), sizeof(about));
    if (!topic && mode == VE_DICTATE && target[0]) {
        strlcat(about, "  " LV_SYMBOL_RIGHT "  ", sizeof(about));
        strlcat(about, target, sizeof(about));
    }
    const bool title = topic || mode != VE_ASK;
    const char *where = place == PLACE_HOME || !cfg_server()->url[0] ? "" : ui_place_symbol(place);
    if (title && where[0]) {
        strlcat(about, "  ", sizeof(about));
        strlcat(about, where, sizeof(about));
    }
    if (strcmp(lv_label_get_text(_place), title ? about : where) != 0) lv_label_set_text(_place, title ? about : where);
    // When idle, add what is waiting (answers for the owner only as a number, never the content) and the battery
    static char hint_buf[256];
    strlcpy(hint_buf, hint, sizeof(hint_buf));
    auto add = [&](const char *line) {
        if (hint_buf[0]) strlcat(hint_buf, "\n", sizeof(hint_buf));
        strlcat(hint_buf, line, sizeof(hint_buf));
    };
    char line[64];
    // Not the first server, or one of the company: add who you are talking to. The symbol is always there
    if ((cfg_server() != cfg_server_home() || place == PLACE_WORK) && (st.state == VE_IDLE || st.state == VE_RECORDING || st.state == VE_DONE)) {
        snprintf(line, sizeof(line), tr("Server: %s"), cfg_server()->name);
        add(line);
    }
    if (st.queued > 0 && st.state != VE_RECORDING && st.state != VE_SENDING) {
        snprintf(line, sizeof(line), "%d %s", st.queued, st.queued == 1 ? tr("recording waiting") : tr("recordings waiting"));
        add(line);
    }
    if (st.state == VE_IDLE || st.state == VE_DONE || st.state == VE_ERROR || st.state == VE_SAVED) {
        if (st.held > 0) {
            snprintf(line, sizeof(line), "%d %s", st.held, st.held == 1 ? tr("answer waiting") : tr("answers waiting"));
            add(line);
        }
        if (st.bat_low) add(tr("Battery almost empty, please charge"));
    }
    hint = hint_buf;

    if (st.hidden) st.transcript[0] = st.answer[0] = 0;   // our own copy
    const View view = recording ? LISTEN : st.answer[0] ? TEXT : st.state == VE_SENDING || st.state == VE_THINKING ? THINK : BUTTON;
    if (view == TEXT) {   // no room for the state: only if it says something the text does not
        if (st.state == VE_ERROR || st.state == VE_SAVED || st.state == VE_SENDING || st.late || st.paused) {
            strlcat(state, hint_buf[0] ? "\n" : "", sizeof(state));
            strlcat(state, hint_buf, sizeof(state));
            strlcpy(hint_buf, state, sizeof(hint_buf));
        }
        state[0] = 0;
    }
    if (strcmp(lv_label_get_text(_state), state) != 0) lv_label_set_text(_state, state);
    if (strcmp(lv_label_get_text(_hint), hint) != 0) lv_label_set_text(_hint, hint);
    if (strcmp(lv_label_get_text(_transcript), st.transcript) != 0) lv_label_set_text(_transcript, st.transcript);
    const ui_look_t look = mode == VE_KIDS ? UI_KIDS : mode == VE_DICTATE ? UI_DICTATION : UI_ASK;
    if (look != _look || force) {
        _look = look;
        ui_ball_look(_icon, look);
        ui_wave_look(_wave, look);
        ui_wave_look(_bar_wave, look);
        ui_accent_look(_bar_mic, look);
        lv_label_set_text(lv_obj_get_child(_bar_mic, 0), ui_look_symbol(look));
    }
    setView(view, st.late && st.hidden);
    show(_pause, st.state == VE_SPEAKING || st.state == VE_THINKING);
    // Three things to tell apart, or one waits for more that does not come: it speaks, more is to come, it is over
    const bool more = st.state == VE_SENDING || st.state == VE_THINKING;
    show(_bar_wave, st.state == VE_SPEAKING);
    show(_bar_more, more);
    show(_bar_mic, st.state != VE_SPEAKING && !more);
    updatePause(st.paused);
    updateMute();   // may be changed from outside, too

    uint32_t h = 2166136261u;   // FNV-1a
    for (const char *c = st.answer; *c; c++) {
        h = (h ^ (uint8_t)*c) * 16777619u;
    }
    if (h != _shown_hash) {
        _shown_hash = h;
        // One part more, or something else? The first paragraph tells, it stays as it is
        const char *first = _para_cnt ? lv_label_get_text(_paras[0]) : "";
        const size_t length = strlen(st.answer);
        const bool more = first[0] && length > _length && strncmp(st.answer, first, strlen(first)) == 0;
        const int before = more ? lv_obj_get_height(_answer_box) : 0;
        const size_t added = more ? length - _length : length;
        _length = length;
        setAnswer(st.answer);
        lv_obj_update_layout(_box);
        _new_y = lv_obj_get_y(_answer_box) + before;
        _new_ms = st.state == VE_SPEAKING && !st.muted ? added * READ_MS : 0;
        _read_ms = 0;
        _goal = -1;
        if (!more) {
            _by_hand = false;
            lv_obj_scroll_to_y(_box, 0, LV_ANIM_OFF);   // muted, it is read from the beginning
        }
        follow();
    }
}

// The text goes along with the voice, a line at a time: a part can be longer than the display is high. Whoever scrolls is left alone
void VoiceApp::follow(void)
{
    if (!_new_ms || _by_hand || _view != TEXT) return;
    static constexpr int LINE = 30;
    const int view = lv_obj_get_height(_box);
    const int end = lv_obj_get_y(_answer_box) + lv_obj_get_height(_answer_box);
    const int y = _new_y + (int)((int64_t)(end - _new_y) * (_read_ms < _new_ms ? _read_ms : _new_ms) / _new_ms);
    int goal = (y - view * 2 / 5) / LINE * LINE;
    if (goal > end - view) goal = end - view;
    if (goal < 0) goal = 0;
    if (goal == _goal) return;
    _goal = goal;
    lv_obj_scroll_to_y(_box, goal, LV_ANIM_ON);
}

// What is visible and where. The heights of the texts decide about the rest, so this runs with every change
void VoiceApp::setView(View view, bool tap_below)
{
    if (view != _view) {
        _view = view;
        show(_icon, view == BUTTON);
        show(_wave, view == LISTEN);
        show(_think, view == THINK);
        show(_bar, view == TEXT);
        show(_corner, view == BUTTON || view == THINK);
        show(_answer_box, view == TEXT);
        show(_transcript, view == THINK || view == TEXT);
        lv_obj_set_style_text_font(_transcript, view == THINK ? ui_font(24) : ui_font(20), LV_PART_MAIN);
        lv_obj_set_style_text_color(_transcript, lv_color_hex(view == THINK ? UI_FG : UI_DIM), LV_PART_MAIN);
        lv_obj_set_style_text_align(_transcript, view == THINK ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
        lv_obj_set_width(_box, 424);
        switch (view) {
        case BUTTON: lv_obj_set_size(_circle, 244, 230); lv_obj_set_pos(_circle, 118, 76); break;
        case LISTEN: lv_obj_set_size(_circle, 480, 480); lv_obj_set_pos(_circle, 0, 0); break;
        case THINK: lv_obj_set_size(_circle, 480, 210); lv_obj_set_pos(_circle, 0, 270); break;
        case TEXT: lv_obj_set_size(_circle, 224, BAR_H); lv_obj_set_pos(_circle, 128, BAR_Y); break;
        }
    }
    show(_box, view == THINK || view == TEXT || tap_below);
    lv_obj_update_layout(_hint);
    lv_obj_update_layout(_state);
    const int hint_h = lv_label_get_text(_hint)[0] ? lv_obj_get_height(_hint) : 0;
    int state_y = 316;
    if (view == LISTEN) state_y = 56;
    if (view == THINK) state_y = 392;
    int hint_y = state_y + lv_obj_get_height(_state) + 6;
    if (view == LISTEN) hint_y = 390;
    if (view == TEXT) hint_y = BAR_Y - 8 - hint_h;
    lv_obj_set_pos(_state, 24, state_y);
    lv_obj_set_pos(_hint, 24, hint_y);
    if (view == THINK) {   // the question in the middle of the upper part, a long one can be scrolled
        lv_obj_set_style_max_height(_box, 200, LV_PART_MAIN);
        lv_obj_set_height(_box, LV_SIZE_CONTENT);
        lv_obj_align(_box, LV_ALIGN_CENTER, 0, -90);
    } else {
        lv_obj_set_style_max_height(_box, LV_COORD_MAX, LV_PART_MAIN);
        const int top = view == TEXT ? 36 : state_y;
        lv_obj_set_height(_box, view == TEXT ? hint_y - 8 - top : 480 - top);
        lv_obj_align(_box, LV_ALIGN_TOP_LEFT, 28, top);
    }
}

// Length of the next section: up to the line break; a very long paragraph is split after an
// end of a sentence (from SOFT bytes on), or else at a space (from HARD bytes on).
static size_t next_para(const char *t, bool *skip_nl)
{
    static constexpr size_t SOFT = 280, HARD = 520;
    size_t i = 0;
    *skip_nl = false;
    for (; t[i]; i++) {
        if (t[i] == '\n') {
            *skip_nl = true;
            return i;
        }
        if (t[i] == ' ') {
            if (i >= SOFT && i > 0 && (t[i - 1] == '.' || t[i - 1] == '!' || t[i - 1] == '?' || t[i - 1] == ':')) {
                return i + 1;
            }
            if (i >= HARD) {
                return i + 1;
            }
        }
    }
    return i;
}

void VoiceApp::setAnswer(const char *text)
{
    static char chunk[640];
    int n = 0;
    const char *p = text;
    while (*p && n < MAX_PARAS) {
        bool skip_nl;
        size_t len = next_para(p, &skip_nl);
        const char *next = p + len + (skip_nl ? 1 : 0);
        if (len == 0) {   // empty line
            p = next;
            continue;
        }
        const char *src;
        if (n == MAX_PARAS - 1 || len >= sizeof(chunk)) {
            src = p;              // last slot or too long: all the rest into this label
            next = p + strlen(p);
        } else {
            memcpy(chunk, p, len);
            chunk[len] = 0;
            src = chunk;
        }
        if (n >= _para_cnt) {
            _paras[n] = label(_answer_box, ui_font(24), UI_FG, "");
            lv_obj_set_width(_paras[n], lv_pct(100));
            lv_label_set_long_mode(_paras[n], LV_LABEL_LONG_WRAP);
            lv_obj_add_flag(_paras[n], LV_OBJ_FLAG_EVENT_BUBBLE);
            _para_cnt = n + 1;
        }
        if (strcmp(lv_label_get_text(_paras[n]), src) != 0) {
            lv_label_set_text(_paras[n], src);   // do not redraw unchanged paragraphs
        }
        n++;
        p = next;
    }
    while (_para_cnt > n) {
        lv_obj_delete(_paras[--_para_cnt]);
        _paras[_para_cnt] = nullptr;
    }
}

// ------------------------------------------------------------------ side key

static void early_task(void *)
{
    // The board manager creates the audio chips ~25 ms after its start, then the display needs another ~2.5 s.
    // Until then bsp_extra_codec_init() returns an error, so wait a moment and ask again.
    vTaskDelay(pdMS_TO_TICKS(40));
    for (int i = 0; i < 150 && bsp_extra_codec_init() != ESP_OK; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    VoiceApp::startButton();
    vTaskDelete(nullptr);
}

void VoiceApp::earlyStart()
{
    if (nvs_flash_init() != ESP_OK) {   // NVS broken or the like: then the normal way through main
        return;
    }
    requestInstance();
    ve_init();
    if (xTaskCreate(early_task, "mv_early", 4096, nullptr, 5, nullptr) != pdPASS)
        ESP_LOGE("key", "no memory to listen to the side key early");
}

void VoiceApp::startButton()
{
    static bool started = false;
    if (started || !_instance) {
        return;
    }
    started = true;
    const gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << KEY_GPIO) | (1ULL << HOME_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    // Fixed memory: at the end of the start there was sometimes none left, and both keys were dead until the next start
    static StackType_t stack[4096];
    static StaticTask_t task;
    xTaskCreateStatic(buttonTask, "mv_key", sizeof(stack), nullptr, 5, stack, &task);
    ESP_LOGI("key", "both keys ready");
}

void VoiceApp::comeBackHere(void)
{
    auto *ctx = getSystemContext();
    auto *app = ctx ? ctx->getManager().getActiveApp() : nullptr;
    if (app && app != this) _from = app->getId();
}

void VoiceApp::openAgain(const char *job, bool kids)
{
    if (!_instance) return;
    _instance->comeBackHere();
    ve_talk_about(nullptr, nullptr);
    ve_read_again(job, kids);
    _instance->openSelf();
}

void VoiceApp::openAbout(const char *about, const char *title)
{
    if (!_instance) return;
    _instance->comeBackHere();
    ve_talk_about(about, title);
    _instance->keyDown();   // like a short press of the key: it records until the next tap or press
    _instance->keyUp();
    _instance->openSelf();
}

void VoiceApp::openSelf()
{
    auto *ctx = getSystemContext();
    if (ctx && ctx->getManager().getActiveApp() != this) {
        systems::base::Context::AppEventData ev = {
            .id = getId(),
            .type = systems::base::Context::AppEventType::START,
            .data = nullptr,
        };
        ctx->sendAppEvent(&ev);
    }
}

// One step back. Runs in the task of the display: closing an app and drawing another one needs more stack than the
// key task has, and that one must never wait for the display.
void VoiceApp::leftKey(void *)
{
    using namespace systems::base;
    VoiceApp *self = _instance;
    auto *ctx = self->getSystemContext();
    auto *app = ctx ? ctx->getManager().getActiveApp() : nullptr;
    ESP_LOGI("key", "left, in app %d", app ? app->getId() : -1);
    if (!app) {
        box_power_go_home();   // from a page with tiles to the start page
    } else if (app != self) {
        ctx->sendNavigateEvent(Manager::NavigateType::BACK);
    } else {
        // Leaving means dropping the recording: nobody would see that it goes on. The voice app itself
        // is only left, not closed: that keeps the last conversation
        const int from = self->_from;
        self->_from = -1;
        self->drop_recording();
        Context::AppEventData ev = {.id = from, .type = Context::AppEventType::START, .data = nullptr};
        if (from >= 0) ctx->sendAppEvent(&ev);
        else ctx->sendNavigateEvent(Manager::NavigateType::HOME);
    }
}

static std::atomic<bool> s_open_pending{false};   // used in the dark: voice app to the front as soon as the display goes on

void VoiceApp::stayBack(void)
{
    s_open_pending = false;
    ve_stay_back();
}

static std::atomic<uint32_t> s_aside_down{0};   // when the side key was pressed during a meeting, 0 = it is not

uint32_t VoiceApp::heldAside(void)
{
    const uint32_t down = s_aside_down;
    return down ? std::max<uint32_t>(now_ms() - down, 1) : 0;
}

void VoiceApp::buttonTask(void *arg)
{
    // stable = released: if the key is already pressed at the start (waking up from
    // deep sleep), that counts as a press and the recording starts at once.
    int stable = 1, sampled = gpio_get_level(KEY_GPIO);
    int64_t sampled_at = esp_timer_get_time();
    // Woken from deep sleep by the side key and already released (short press): treat it like a short
    // press with a dark box -> recording runs until the next press (pling as soon as the microphone runs).
    if (box_power_woke_by_key() && sampled == 1 && _instance) {
        box_power_keep_dark();
        _instance->keyDown();
        _instance->keyUp();
        s_open_pending = true;
    }
    int home_stable = 1, home_sampled = 1;
    bool left_pending = false;
    int64_t home_at = 0;
    for (;;) {
        int64_t t = esp_timer_get_time();

        if (s_open_pending && box_power_screen() != BOX_SCREEN_OFF && _instance &&
            esp_lv_adapter_lock(20) == ESP_OK) {
            if (s_open_pending.exchange(false)) _instance->openSelf();   // stayBack() may have come while waiting for the lock
            esp_lv_adapter_unlock();
        }

        // Asked for in the dark ("start a meeting"): commands are done in the task of the display, which stands still
        // without light. Nothing would happen, although the answer has just said so
        if (box_power_screen() == BOX_SCREEN_OFF && ve_command_waiting()) {
            stayBack();
            box_power_wake();
        }

        // left key: one step back. If the display is off, it only goes on, because nobody sees what they are leaving
        int hl = gpio_get_level(HOME_GPIO);
        if (hl != home_sampled) {
            home_sampled = hl;
            home_at = t;
        } else if (hl != home_stable && t - home_at >= 30000) {
            home_stable = hl;
            if (hl == 0 && ve_aside()) {
                box_power_wake();   // a meeting is being recorded: only look at it
            } else if (hl == 0) {
                left_pending = box_power_screen() != BOX_SCREEN_OFF;
                box_power_wake();
            }
        }
        if (left_pending && _instance && esp_lv_adapter_lock(20) == ESP_OK) {
            lv_async_call(leftKey, nullptr);
            esp_lv_adapter_unlock();
            left_pending = false;
        }

        int lvl = gpio_get_level(KEY_GPIO);
        if (lvl != sampled) {
            sampled = lvl;
            sampled_at = t;
        } else if (lvl != stable && t - sampled_at >= 30000) {
            stable = lvl;
            VoiceApp *self = _instance;
            s_aside_down = lvl == 0 && ve_aside() ? std::max<uint32_t>(now_ms(), 1) : 0;
            if (lvl == 0 && ve_aside()) {
                box_power_wake();
            } else if (self && lvl == 0) {
                // Display off: stay dark, feedback only by sound (pling/plong). Otherwise as usual:
                // display on and voice app to the front. A press always records, also while an answer is
                // read out or waited for (follow-up); the interrupted answer does not get lost.
                if (box_power_screen() == BOX_SCREEN_OFF) {
                    box_power_keep_dark();
                    s_open_pending = true;
                    self->keyDown();
                } else {
                    self->keyDown();   // first of all: drawing (long text) and updates sometimes hold the LVGL lock for long
                    box_power_wake();
                    // The key always belongs to the voice app: open it from everywhere. Above, as soon as the display is free:
                    // waiting for it here made a short press look like a long one, and the recording ended at once
                    s_open_pending = true;
                }
            } else if (self) {
                self->keyUp();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

} // namespace esp_brookesia::apps
