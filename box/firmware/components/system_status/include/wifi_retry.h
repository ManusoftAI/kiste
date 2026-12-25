// How long to wait before the next search for a known Wi-Fi. A search keeps the radio on for some seconds, and out on a walk
// it finds nothing for an hour: on battery it gets rarer after a minute. Switching the display on (system_status.cpp) or
// talking (voice_engine.c) searches once at once. Tested in tests/box/test_wifi_retry.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define WIFI_RETRY_FAST_S 60

// last_ms: the previous pause, 0 = none yet. searching_s: since it was lost, see wifi_retry_used
static inline uint32_t wifi_retry_ms(uint32_t last_ms, uint32_t searching_s, bool on_battery)
{
    if (!on_battery || searching_s < WIFI_RETRY_FAST_S) return last_ms == 0 ? 4000 : last_ms < 5000 ? 2 * last_ms : 10000;
    return searching_s < 3 * 60 ? 20000 : searching_s < 10 * 60 ? 40000 : 60000;
}

// The box is being used: searching_s from now on. The quick searches at the beginning do not start again.
static inline uint32_t wifi_retry_used(uint32_t searching_s)
{
    return searching_s < WIFI_RETRY_FAST_S ? searching_s : WIFI_RETRY_FAST_S;
}
