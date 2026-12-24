#pragma once
// Records a meeting to the microSD, for as long as the battery lasts and also without Wi-Fi. While it runs, the voice
// engine rests and no update restarts the box.
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MEET_IDLE, MEET_STARTING, MEET_RECORDING, MEET_SAVING } meet_state_t;
typedef enum {
    MEET_OK,          // stopped by hand, or nothing recorded yet
    MEET_BUSY,        // not started: a question or answer is running
    MEET_UPDATE,      // not started: an update is loading
    MEET_BATTERY,     // not started or ended: almost empty
    MEET_NO_CARD,     // not started
    MEET_FULL,        // not started: no room on the card
    MEET_CARD,        // ended: the card failed or is full
    MEET_AUDIO,       // the microphone failed
} meet_note_t;

typedef struct {
    meet_state_t state;
    meet_note_t note;     // about the last start or end
    uint32_t seconds;     // of the current or last recording
    int level;            // 0..100
} meet_status_t;

bool meeting_start(void);          // false: see note
void meeting_stop(void);
void meeting_get(meet_status_t *out);

#ifdef __cplusplus
}
#endif
