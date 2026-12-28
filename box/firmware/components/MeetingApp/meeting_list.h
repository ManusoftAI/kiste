#pragma once
// The list of meetings: what is on the card and what the server knows, put together. No LVGL, no network: tests/box
#include <stdbool.h>
#include <stdint.h>
#include "meeting_file.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ML_MAX 40

typedef enum { ML_CARD, ML_SENDING, ML_WAITING, ML_WRITING, ML_FAILED, ML_SILENT, ML_NAMES, ML_READY, ML_GONE } ml_state_t;

typedef struct {
    char id[40];
    char title[96];     // "" = none yet
    int64_t t;          // Unix time of the start, 0 = unknown
    int seconds;        // 0 = unknown
    int days;           // until the server deletes the recording, -1 = it is gone or not there yet
    ml_state_t state;
    bool done;          // the server has all of it in writing: not needed on the card any more
} ml_item_t;

int ml_parse(const char *json, ml_item_t *out, int max);   // answer of /api/box/meetings; -1 = that is none
// Newest first, without those that were deleted at the server (ML_GONE). `sending`: id of the meeting on its way, or ""
int ml_merge(const mf_card_t *card, int cards, const ml_item_t *server, int servers, const char *sending, ml_item_t *out,
             int max);

typedef struct { int first, quiet_from, quiet_until; } ml_times_t;   // seconds, hours: box_tune.h

// The box sleeps while the server writes a meeting down. In how many seconds should it wake up and look? 0 = not any more, or
// it would be night then. tries: how often it has looked in vain, seconds: length of the recording, minute: of the day, -1 = no clock
int ml_alarm(const ml_times_t *times, int tries, int seconds, int minute);
// Is a meeting of that length written down so soon that it pays to stay awake for it (ML_WATCH_S at most)?
#define ML_WATCH_S 120
bool ml_watch(int seconds);
bool ml_news(ml_state_t state);   // is that worth the gong?
bool ml_night(const ml_times_t *times, int minute);   // no gong

#ifdef __cplusplus
}
#endif
