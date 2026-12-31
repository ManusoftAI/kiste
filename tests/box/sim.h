// Simulated box + fake server for test_engine.c
#pragma once
#include "idf_stub.h"
#include "cJSON.h"

typedef struct {
    char id[40], created[40], who[12], cut[40], about[64];
    char servers[200];                // what it can choose from, as sent
    char device[16];                  // which box asked
    int heard, parts, posts;          // posts: uploaded this many times (same ID = repetition)
    int srv;                          // server 1 or 2
    int64_t at, delay;                // created, until the first part (us)
    int samples;
    bool empty;                       // nothing was said in it
    bool kids;                        // asked in the kids mode
    bool notice;                      // "your recordings have arrived", no question
    bool with_other;                  // its answer is in that of another one
} sim_job_t;

typedef struct {   // survives a simulated restart (shared memory)
    int64_t now;
    int server;                       // chosen server of the box
    int next_server;                  // after the setup, 0 = unchanged
    void (*setup_closed)(void);
    bool mac_off;                     // only the second server
    int leaks;                        // token of one server sent to the other
    bool wlan, tunnel_wanted, tunnel_up, server_up, board_late;
    int lose_next;                    // this many answers to "is there a part?" get lost
    bool no_restart;                  // updates have to wait, however long it takes
    int log_reads;                    // how often the log was read for sending
    int log_size, log_got, log_refused;   // bytes in it, bytes the server has got, this many uploads it does not take
    int64_t frames;                   // put out by the loudspeaker
    int last_sample, steps_back;      // of the left side; how often it was lower than the one before
    int lose_replies;                 // this many answers to uploads get lost
    int screen;                       // box_screen_t
    bool done_sound;                  // the switch in the settings
    bool alone;                       // the alarm woke the box, nobody is there
    char who[12];                     // the server sorts the next recording like this
    int parts;                        // parts of the answer to the next recording
    char todo[112];                   // the server wants this done after the answer
    bool say_nothing;                 // the server hears nothing in the next recording
    int64_t voice_us;                 // so long the server needs to voice each part, 0 = half a second
    int part_s;                       // each of them this many seconds long, 0 = 1
    int64_t sound_at, worst_gap;      // last sound, longest silence between two sounds (us)
    int searches;                     // the engine asked for Wi-Fi to be looked for now
    int64_t delay;
    // disturbances
    bool frozen;                      // Wi-Fi connected, but nothing gets through any more
    int64_t latency;                  // until the server answers (us)
    int rate;                         // bytes/s in both directions, 0 = fast
    int ask_status, ask_status_n;     // the server refuses this many uploads with this HTTP code
    int lose_parts;                   // this many downloads of a part break off in the middle
    bool parts_down;                  // parts do not arrive at all, everything else does
    int part_status;                  // HTTP code instead of the part
    bool part_no_address;             // the server names a part without its own address
    int broken, broken_status;        // the server has an error with this job (1 = the first), with this HTTP code
    bool gone;                        // the server no longer knows any job
    int arrived_s;                    // so long the server needs for what was sent late, 0 = it is too old to say so
    int arrived_asked, arrived_n;     // how often the box asked, how many were open
    int text_len;                     // length of the recognised question and of every part (umlauts), 0 = short
    bool mic_broken, audio_taken;
    bool card_hangs;                  // nothing gets onto the microSD
    int bat;                          // battery in %, 0 = no value yet
    bool charging;
    int64_t press_at;                 // last press of the key
    int presses, plings, worst_ms;    // longest time from the press to the pling
    int requests;                     // all HTTP requests that have reached a device
    int kids_status;                  // HTTP code of the kids mode, 0 = it is there
    bool no_dictation;                // the server is too old for it
    int64_t dictate_us;               // so long it takes to write a text down
    int texts;                        // dictations that have arrived, texts_same: the last one again
    int texts_same;
    int inserts;                      // of those, how many may be written into a computer. computer: there is one
    const char *change;   // what a dictation has done to a text that stands on the computer
    bool computer;
    char text_id[40];
    int jobs_n;
    sim_job_t jobs[64];
    int failed_starts;                // simulated starts that crashed or found an error
    int saving_uploads;               // uploads that began with Wi-Fi power saving on
    char trace[8192];                 // what is heard and seen, e.g. "pling plong 1/1 1/2 "
    char dir[64];
} sim_t;
extern sim_t *S;
void sim_other_box(void);         // somebody asks at another box of the same server

void sim_at(double s, void (*fn)(void));       // run at this time (seconds after the start)
void sim_run(double s);                        // let the engine run for this long
void sim_boot(void (*script)(void), bool deepsleep);   // one start of the box in a process of its own
void sim_reset(void);                          // everything new, for each test
extern bool sim_verbose;
