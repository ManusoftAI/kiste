#pragma once
// What the server says about earlier conversations and dictations, see docs/protocol.md. Plain C, tested on the PC.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HP_ITEMS 30
#define HP_TURNS 12        // the last ones: more is read at the computer
#define HP_TEXT 1500       // bytes of a question or an answer, a longer one is cut

typedef struct {
    char id[64];
    char text[240];        // what it was about, or its first question; the beginning of a dictation
    int64_t t;
    int n;                 // questions, 0 for a dictation
    bool on;               // the next question belongs to it anyway
} hp_item_t;

typedef struct {
    char question[HP_TEXT], answer[HP_TEXT];
    char job[40];          // the answer can be heard again there, "" = it cannot
} hp_turn_t;

int hp_talks(const char *json, hp_item_t *out, int max);               // -1 = that is no list
int hp_texts(const char *json, hp_item_t *out, int max, int *days);    // days: so long they are kept
int hp_turns(const char *json, hp_turn_t *out, int max);               // of one conversation, the oldest first
bool hp_text(const char *json, char *out, size_t n);                   // one dictation, whole
bool hp_inserted(const char *json);                                    // a computer has written it

#ifdef __cplusplus
}
#endif
