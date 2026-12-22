#include "key_logic.h"

key_action_t key_down(key_logic_t *k, uint32_t now, bool recording)
{
    if (k->state != KEY_IDLE && recording) {
        k->state = KEY_IDLE;
        return KEY_SEND;
    }
    k->state = KEY_PRESSED;
    k->at = now;
    return KEY_START;
}

key_action_t key_up(key_logic_t *k, uint32_t now)
{
    if (k->state != KEY_PRESSED) return KEY_NOTHING;
    if (now - k->at < KEY_HOLD_MS) {
        k->state = KEY_LATCHED;
        return KEY_NOTHING;
    }
    k->state = KEY_IDLE;
    return KEY_SEND;
}

void key_sync(key_logic_t *k, uint32_t now, bool recording)
{
    if (k->state != KEY_IDLE && !recording && now - k->at > KEY_SETTLE_MS) k->state = KEY_IDLE;
}

key_action_t key_app_closed(key_logic_t *k, bool recording)
{
    const bool ours = k->state != KEY_IDLE && recording;
    k->state = KEY_IDLE;
    return ours ? KEY_CANCEL : KEY_NOTHING;   // never stop a running answer
}
