#pragma once
// The voice engine of the box, runs in a task of its own:
// record (24 kHz, mean of both microphones) -> upload to the server, /api/ask -> get the answer part by part
// with /next, show the text and (if not muted) play the sound.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VE_ERR_LATER "The answer comes later"   // comes by itself, no new attempt needed

typedef enum {
    VE_IDLE,        // ready
    VE_RECORDING,   // is recording
    VE_SENDING,     // is uploading the recording
    VE_THINKING,    // is waiting for the answer
    VE_SPEAKING,    // answer is running (text + sound)
    VE_DONE,        // answer is done
    VE_ERROR,       // the text is in error
    VE_SAVED,       // no network: the recording is on the microSD and gets out later
} ve_state_t;

// What becomes of what is said: an answer, an answer for a child whoever speaks, or a text
typedef enum { VE_ASK, VE_KIDS, VE_DICTATE } ve_mode_t;

typedef struct {
    ve_state_t state;
    ve_mode_t mode;         // of the recording this is about
    uint32_t seq;           // grows with every change
    uint32_t rec_ms;        // length of the current/last recording
    int level;              // level of the recording 0..100 (for the display)
    bool muted;
    bool paused;            // reading out is on hold (pause key)
    bool replay;            // answer caught up later (the box was gone when it came)
    bool again;             // an answer from an earlier conversation is read out once more
    bool late;              // the shown answer belongs to a saved question: a tap reads it out
    bool hidden;            // with late: arrived muted and in the dark, only show the text after a tap
    int held;               // finished answers waiting for the owner because a stranger's voice asked last
    bool bat_low;           // battery almost empty and not on the cable
    int queued;             // recordings waiting on the microSD to be sent
    bool inserted;          // VE_DONE of a dictation: a computer has put it where the cursor stands
    bool changed;           // and with that changed a text there; without `inserted` it could not
    bool wait_net;          // VE_SENDING: still waiting for the Wi-Fi
    char transcript[512];   // what was recognised
    char answer[4096];      // text of the answer, grows part by part
    char error[128];
} ve_status_t;

void ve_init(void);
void ve_board_ready(void);        // board manager and display are ready: from now on the engine may use the microSD
void ve_start_recording(void);   // interrupts a running answer
void ve_stop_and_send(void);
void ve_cancel(void);
// Another server (number from box_config). Waiting or reading out ends, nothing gets lost.
// false = not now: a recording is running
bool ve_use_server(int id);
// The same, asked for by voice: only if it answers. Otherwise there is a tock, and ve_server_silent() is true for a while
void ve_try_server(int id);
bool ve_server_silent(void);
// Something else needs the microphone for long (meeting): no recording, no gong, no deep sleep, no update until false.
// Answers that come meanwhile are announced afterwards. false = not now: a question or answer is running
bool ve_set_aside(bool on);
// What was asked for by voice and has to be done by the box ("meeting.start"), one after the other, each once, as soon as the answer has been read out.
// Forgotten if a new question comes first
bool ve_take_command(char *out, size_t n);
bool ve_command_waiting(void);   // there is one, and it can be done now. In the dark nobody takes it: switch the display on
bool ve_aside(void);
// Something else was opened by voice: do not bring the voice app to the front when the display goes on
void ve_stay_back(void);
// From now on the questions are about something from an app ("meetings:<id>"): a conversation of its own at the server.
// title is shown meanwhile, a finished conversation about something else disappears. Ends with NULL, or by itself 10 min after the last word: a later question means something else
void ve_talk_about(const char *about, const char *title);
bool ve_about(char *title, size_t n);   // false = about nothing special
// For everything that is said from now on, also with the key. Ends by itself 10 min after the last word, like ve_talk_about, and in
// deep sleep: nobody would know what the key does. Something from an app is always asked about
void ve_set_mode(ve_mode_t mode);
ve_mode_t ve_get_mode(void);
bool ve_stranger(void);           // somebody else than the owner spoke last: show nothing that belongs to the owner
bool ve_online(void);             // Wi-Fi is there, and the tunnel if the server needs it
void ve_keep_awake(bool on);      // something else is being sent: no deep sleep
void ve_set_muted(bool muted);
bool ve_get_muted(void);
void ve_get_status(ve_status_t *out);   // ~4.8 KB: never copy it to a small task stack
ve_state_t ve_get_state(void);
int ve_play_level(void);                // 0..100, how loud the answer is right now
bool ve_has_new(void);                  // an announced answer has not been looked at/read out yet
int ve_held(void);                      // see ve_status_t.held, without a copy
/** true as soon as something of the current answer has arrived. */
bool ve_answer_started(void);           // only the state, without a copy
bool ve_busy(void);               // recording, sending or reading out (keeps the display on)
bool ve_in_use(void);             // and waiting for the answer: no update, no restart now
bool ve_resting(void);            // nothing on the display that somebody waits for or reads: the idle picture may cover it
bool ve_recording(void);          // is recording or about to start
void ve_toggle_pause(void);       // pause reading out / go on at the same place
bool ve_get_paused(void);
// Called from the voice task before a missed answer is caught up: display on + open the app
void ve_set_foreground_cb(void (*cb)(void));
void ve_gong(void);               // something of an app is ready. Not while muted, and only after a conversation that is running
void ve_read_late(void);          // read out the shown answer to a saved question now
// Reads an answer from an earlier conversation out again, that of this job. Nobody is asked for it, and it belongs to no question.
// Ends what is being read out right now; what is still awaited comes afterwards
void ve_read_again(const char *id, bool kids);
// Take a finished answer off the display (it goes off: nobody should read it there later). A shown answer
// to a saved question that was not read out yet stays.
void ve_forget_shown(void);
bool ve_dictated(char *out, size_t n);   // the text that was just dictated, in one line, as long as it may be shown
// For deep sleep: true while an answer, saved recordings or answers to them are open (at most 5 min)
bool ve_hold_awake(void);

// system sounds (can be left out with CONFIG_BOX_SYSTEM_SOUNDS)
enum { VE_JINGLE_START, VE_JINGLE_UPDATE, VE_JINGLE_UPDATED };
void ve_play_jingle(int kind);

#ifdef __cplusplus
}
#endif
