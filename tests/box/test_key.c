// Key logic (key_logic.c): hold, press shortly, and what happens when the recording ends by itself
#include <stdio.h>
#include <stdlib.h>
#include "key_logic.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    key_logic_t k = {0};
    // hold and release
    CHECK(key_down(&k, 1000, false) == KEY_START && k.state == KEY_PRESSED);
    CHECK(key_up(&k, 3000) == KEY_SEND && k.state == KEY_IDLE);
    CHECK(key_up(&k, 3001) == KEY_NOTHING);
    // short, then short again: send, and the second release starts nothing
    CHECK(key_down(&k, 5000, false) == KEY_START);
    CHECK(key_up(&k, 5000 + KEY_HOLD_MS - 1) == KEY_NOTHING && k.state == KEY_LATCHED);
    CHECK(key_down(&k, 9000, true) == KEY_SEND);
    CHECK(key_up(&k, 9100) == KEY_NOTHING && k.state == KEY_IDLE);
    // Grenze
    key_down(&k, 0, false);
    CHECK(key_up(&k, KEY_HOLD_MS) == KEY_SEND);
    // the recording ended by itself (maximum length, too short): the next press starts anew instead of doing nothing
    key_down(&k, 20000, false);
    key_up(&k, 20100);
    CHECK(key_down(&k, 90000, false) == KEY_START);
    key_up(&k, 92000);
    // display: only reset after the time it takes to start
    key_down(&k, 100000, false);
    key_up(&k, 100100);
    key_sync(&k, 100000 + KEY_SETTLE_MS, false);
    CHECK(k.state == KEY_LATCHED);
    key_sync(&k, 200000, true);
    CHECK(k.state == KEY_LATCHED);
    key_sync(&k, 200000, false);
    CHECK(k.state == KEY_IDLE);
    // app closed: only cancel your own recording, never a running answer
    CHECK(key_app_closed(&k, false) == KEY_NOTHING);
    key_down(&k, 300000, false);
    key_up(&k, 300100);
    CHECK(key_app_closed(&k, false) == KEY_NOTHING && k.state == KEY_IDLE);
    key_down(&k, 400000, false);
    CHECK(key_app_closed(&k, true) == KEY_CANCEL && k.state == KEY_IDLE);
    // the clock overflows after 49 days
    key_down(&k, 0xFFFFFF00u, false);
    CHECK(key_up(&k, 0x00000200u) == KEY_SEND);

    // Random sequences: every press does something, only what was recorded is sent
    srand(1);
    uint32_t now = 0;
    bool rec = false, down = false;
    k = (key_logic_t){0};
    for (int i = 0; i < 200000; i++) {
        now += (uint32_t)(rand() % 900);
        key_action_t a = KEY_NOTHING;
        switch (rand() % 5) {
        case 0:
        case 1:
            a = down ? key_up(&k, now) : key_down(&k, now, rec);
            if (!down) CHECK(a == KEY_START || a == KEY_SEND);
            down = !down;
            break;
        case 2: rec = false; break;   // the engine ends it itself
        case 3: key_sync(&k, now, rec); break;
        default: a = rand() % 20 ? KEY_NOTHING : key_app_closed(&k, rec); break;
        }
        if (a == KEY_START) rec = true;
        if (a == KEY_CANCEL) CHECK(rec);
        if (a == KEY_SEND || a == KEY_CANCEL) rec = false;
        CHECK(!(rec && k.state == KEY_IDLE && !down) || a == KEY_START);   // never a recording that nobody can end
    }
    printf("Key logic: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
