#pragma once
// Meaning of a key press (side key and circle on the display): hold = talk, releasing sends it;
// press shortly = recording goes on, the next press sends it. Pure logic without hardware (tests/box/test_key.c).
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KEY_HOLD_MS 400    // from here on a press counts as "hold"
#define KEY_SETTLE_MS 1500 // it may take this long until the recording really runs after the press

typedef enum { KEY_IDLE, KEY_PRESSED, KEY_LATCHED } key_state_t;   // LATCHED: pressed shortly, the recording goes on
typedef enum { KEY_NOTHING, KEY_START, KEY_SEND, KEY_CANCEL } key_action_t;
typedef struct {
    key_state_t state;
    uint32_t at;           // when it was pressed (ms)
} key_logic_t;

// recording: is the engine recording (or about to)? It can end a recording by itself
// (maximum length, error, released too early), then the next press is a new beginning again.
key_action_t key_down(key_logic_t *k, uint32_t now, bool recording);
key_action_t key_up(key_logic_t *k, uint32_t now);
void key_sync(key_logic_t *k, uint32_t now, bool recording);   // regularly, for the display
key_action_t key_app_closed(key_logic_t *k, bool recording);

#ifdef __cplusplus
}
#endif
