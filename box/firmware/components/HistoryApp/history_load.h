#pragma once
// Gets earlier conversations and dictations from the server, in a task of its own: the display never waits.
#include "history_parse.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { HL_TALKS, HL_KIDS, HL_TEXTS } hl_kind_t;
typedef enum { HL_LOADING, HL_READY, HL_OFFLINE, HL_OLD, HL_NO_KIDS, HL_GONE } hl_state_t;   // OLD: the server does not know such a list

typedef struct {
    hl_state_t state;
    int n, days;
} hl_info_t;

#define HL_WHOLE 6000      // bytes of a dictation that is opened

bool hl_start(void);
void hl_list(hl_kind_t kind);                  // show this list, asked for again every few seconds until hl_stop()
void hl_open(const char *id);                  // show this one of it, NULL = the list again
void hl_look(void);                            // has anything been added to the one that is open? hl_page() only has a new version if so
void hl_stop(void);
void hl_go_on(void);                           // the next question belongs to the one that is open
void hl_delete(void);                          // the dictation that is open
void hl_insert(void);                          // the same, where the cursor stands on the computer that was used last
#define HL_NOBODY 2
int hl_done(void);                             // of the last three: 0 = not yet, 1 = done, HL_NOBODY = no computer took it, -1 = it did not work. Told once
// Copies what is there, if it is another version than the one you have. Returns the version
unsigned hl_items(unsigned have, hl_info_t *info, hp_item_t *out);
unsigned hl_page(unsigned have, hl_info_t *info, hp_turn_t *turns, char *text);   // n turns, or the text of a dictation

#ifdef __cplusplus
}
#endif
