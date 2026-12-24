#pragma once
// Brings the meetings from the microSD to the server they were recorded for, when nothing else is going on.
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MEET_ALL_SENT, MEET_WAITING, MEET_SENDING } meet_upload_t;

bool meeting_upload_start(void);          // once
void meeting_upload_look(void);           // there is a new meeting
meet_upload_t meeting_upload_state(void);

#ifdef __cplusplus
}
#endif
