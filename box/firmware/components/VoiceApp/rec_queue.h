#pragma once
// Queue of recordings on the microSD: while you speak, every recording is already written as WAV
// (16 kHz, mono) to /sdcard/kiste/queue/<uuid>.part, afterwards renamed to <uuid>.wav, and only
// deleted when the server has accepted it. Next to it <uuid>.json with time and note about an interruption.
// A file that broke off while recording (battery empty, crash) is rescued at the next start.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RQ_RATE 16000

typedef struct {
    char id[40];          // UUID = job ID at the server (so the upload can be repeated)
    int64_t recorded_at;  // Unix time of the recording, 0 = clock was not set
    char cut[40];         // answer interrupted while being read out (goes to the server as well)
    int cut_heard;
    char about[64];       // started in an app: "app:key", a conversation of its own at the server
    int mode;             // ve_mode_t: what becomes of it
    int server;           // for this server (cfg_server_id), 0 = 1
    uint32_t samples;     // length in samples (16 kHz)
} rq_item_t;

void rq_init(void);                        // once at the start: read the queue, rescue leftovers
void rq_set_server(int id);                // from now on only recordings for this one; the others wait on the card
int rq_count(void);                        // waiting recordings (without access to the card)

// Recording: begin -> push ... -> end. Without a card begin returns false, then the recording is only in RAM.
bool rq_rec_begin(const rq_item_t *meta);
bool rq_rec_push(const int16_t *samples, size_t n);   // false = the card cannot keep up / error
// keep = false: drop it (too short, cancelled). true = complete, is in the queue
bool rq_rec_end(bool keep);
// After an error of the card, instead of rq_rec_end: true = what it has got is in the queue, because that is more than the
// have samples in RAM. In any case the next recording can use the card again.
bool rq_rec_rescue(size_t have);
// Save a complete recording from RAM in one go (it ran before the card was ready)
bool rq_save(const rq_item_t *meta, const int16_t *samples, size_t n);

// Sending: open the oldest recording, read the data (without WAV header), close; remove it after success
bool rq_open_oldest(rq_item_t *out);
bool rq_open(const char *id, rq_item_t *out);   // a certain one (the one just recorded)
size_t rq_read(void *buf, size_t len);
void rq_close(void);
void rq_remove(const char *id);
bool rq_reject(const char *id);   // refused by the server: leave it as <uuid>.bad, does not block the queue. The same happens if
                                  // it cannot be opened

#ifdef __cplusplus
}
#endif
