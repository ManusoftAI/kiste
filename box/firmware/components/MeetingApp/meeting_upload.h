#pragma once
// Brings the meetings from the microSD to the server they were recorded for, when nothing else is going on.
#include <stdbool.h>
#include "meeting_list.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MEET_ALL_SENT, MEET_WAITING, MEET_SENDING } meet_upload_t;

bool meeting_upload_start(void);          // once
void meeting_upload_look(void);           // there is a new meeting
meet_upload_t meeting_upload_state(void);

// The list of meetings is kept up to date while it is open. Returns its version (0 = not read yet), and copies it into
// out if that is another one than `have`. *online: the server has answered the last time.
void meeting_list_open(bool open);
void meeting_list_ask(void);              // once, also while it is not open
unsigned meeting_list_get(unsigned have, ml_item_t *out, int *n, bool *online);   // out: ML_MAX entries

// The box sleeps while the server writes a meeting down, wakes up to look, and sounds the gong when it is done.
int meeting_alarm(void);                        // for box_power_set_alarm_cb
bool meeting_news(ml_item_t *out, bool take);   // one that is done and that nobody has seen yet. take: now it was seen

#ifdef __cplusplus
}
#endif
