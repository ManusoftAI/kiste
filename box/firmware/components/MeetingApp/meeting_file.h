#pragma once
// A meeting on the microSD: /sdcard/kiste/meetings/<id>/ with meta.json (when and for which server), the recording as
// 000.opus, 001.opus ... (Ogg Opus, 5 minutes each, every one can be played by itself) and end.json (length and why it
// ended). Without end.json it broke off (battery empty, crash): then everything up to the last few seconds is there,
// Ogg needs no repair. All functions belong to one task, which holds a lease of the card.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MF_RATE 24000                   // as the microphones run
#define MF_PACKET_MS 20
#define MF_PIECE_PACKETS (5 * 60 * 1000 / MF_PACKET_MS)   // the encoder starts anew here as well
#define MF_MAX_PACKET 1275              // the most Opus allows for one frame

bool mf_begin(const char *id, int64_t started_at, int server);   // started_at: Unix time, 0 = clock was not set
bool mf_packet(const uint8_t *data, size_t len);                 // the next MF_PACKET_MS; false = the card fails
bool mf_end(const char *why);                                    // also after an error: saves what it has got
// Sending them, one file after the other. May run while a meeting is recorded: that one is left alone.
typedef struct {
    char id[40], name[16], path[112];
    int n;                                                       // position in its meeting
} mf_file_t;
bool mf_todo(int server, mf_file_t *out);                        // the next one for this server; false = all sent
bool mf_sent(const mf_file_t *f);                                // it is there. The recording stays on the card
// What is on the card for this server, the one being recorded left out
typedef struct {
    char id[40];
    int64_t t;
    int seconds;                                                 // 0 = it broke off, unknown
    bool sent;                                                   // all of it
} mf_card_t;
int mf_list(int server, mf_card_t *out, int max);
bool mf_delete(const char *id);                                  // only one that was sent as a whole
uint32_t mf_packets(void);                                       // since mf_begin

#ifdef __cplusplus
}
#endif
