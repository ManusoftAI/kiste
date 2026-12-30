#pragma once

#include "box_ui.h"
#include "key_logic.h"
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {

/**
 * Voice app: talk to the agent by key.
 * Side key (GPIO18) or large circle: short = recording on/off, hold = recording while pressed.
 * The key opens the app from everywhere.
 */
class VoiceApp: public systems::phone::App {
public:
    static VoiceApp *requestInstance();
    ~VoiceApp();

    // Call after installApp: starts reading the keys
    static void startButton();
    // Touch on the button of the start screen, before the app opens: starts to record at once. held = the finger is still
    // down, the recording ends with it; otherwise the next tap ends it. Only looks if an answer is there or on its way.
    static void talk(bool held);
    // Opens the app for a conversation of its own about something, see ve_talk_about, and records the first question
    // at once. It ends when the app is left: the left key then leads back to the app that opened it
    static void openAbout(const char *about, const char *title);
    // Opens the app and reads an earlier answer out again, see ve_read_again. The left key leads back as well
    static void openAgain(const char *job, bool kids);
    // Before something else is opened by voice: the question was asked in the dark, and the voice app would open on top
    // of it as soon as the display goes on
    static void stayBack(void);
    // While a meeting is recorded the side key does not talk: for how many ms has it been held? 0 = it is not pressed
    static uint32_t heldAside(void);
    void drop_recording(void);   // leaving the app: a recording must not go on unseen
    // Woken from deep sleep by the side key: call at the very beginning of app_main. Starts voice engine
    // and key as soon as the audio chips are ready (~0.8 s), while the display still needs ~2.5 s.
    static void earlyStart();

protected:
    VoiceApp();

    bool run(void) override;
    bool back(void) override;
    bool close(void) override;
    bool init(void) override;

private:
    static VoiceApp *_instance;

    lv_obj_t *_circle = nullptr;  // the second key, invisible
    lv_obj_t *_icon = nullptr;    // the large button
    lv_obj_t *_state = nullptr;
    lv_obj_t *_hint = nullptr;
    lv_obj_t *_box = nullptr;
    lv_obj_t *_transcript = nullptr;
    // Answer as paragraphs, each with a label of its own: while scrolling, LVGL draws the display in
    // strips of 4 lines and for each strip measures the text of a label from the beginning. With one
    // single long label that stutters, small labels outside the strip are skipped.
    static constexpr int MAX_PARAS = 48;
    lv_obj_t *_answer_box = nullptr;
    lv_obj_t *_paras[MAX_PARAS] = {};
    int _para_cnt = 0;
    void follow(void);
    int _new_y = 0, _goal = -1;   // where the part begins that is read out now, and where the text was scrolled for it
    uint32_t _new_ms = 0, _read_ms = 0;   // how long it takes, about, and how much of that is over. 0 = nothing is read
    size_t _length = 0;           // of the shown answer
    bool _by_hand = false;        // somebody has scrolled this answer
    uint32_t _shown_hash = 0;   // checksum of the shown answer (saves 4 KB of internal RAM)
    lv_obj_t *_wave = nullptr;    // while listening
    lv_obj_t *_think = nullptr;
    lv_obj_t *_bar = nullptr;     // below the answer: pause, what goes on, sound
    lv_obj_t *_bar_wave = nullptr;
    lv_obj_t *_bar_more = nullptr;
    lv_obj_t *_bar_mic = nullptr;
    lv_obj_t *_mute_label = nullptr;
    lv_obj_t *_corner = nullptr;  // sound, when there is no bar
    lv_obj_t *_corner_label = nullptr;
    int _view = -1;
    ui_look_t _look = UI_ASK;   // ask, dictate or kids: its colours
    lv_obj_t *_pause = nullptr;
    lv_obj_t *_pause_label = nullptr;
    lv_obj_t *_place = nullptr;   // where the server is, if not at home
    lv_timer_t *_timer = nullptr;
    uint32_t _seen_seq = UINT32_MAX;

    int _from = -1;             // ID of the app that opened this one with openAbout() or openAgain()
    void comeBackHere(void);
    static void leftKey(void *);
    bool _finger = false;       // recording as long as the finger from the start screen is down
    key_logic_t _key = {};      // side key (own task) and circle (LVGL): only under s_key_lock

    void keyDown(void);         // without LVGL lock: the recording should not wait for the drawing
    void keyUp(void);
    void refresh(bool force);
    void setAnswer(const char *text);
    void updateMute(void);
    void updatePause(bool paused);
    enum View { BUTTON, LISTEN, THINK, TEXT };
    void setView(View view, bool tap_below);

    static void timerCb(lv_timer_t *timer);
    static void circleCb(lv_event_t *e);
    static void muteCb(lv_event_t *e);
    static void pauseCb(lv_event_t *e);
    static void boxCb(lv_event_t *e);
    static void foreground(void);   // from the voice task: display on + open the app
    static void buttonTask(void *arg);
    void openSelf();   // under the LVGL lock
};

} // namespace esp_brookesia::apps
