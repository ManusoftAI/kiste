// How strongly the box transmits. With the full 20 dBm its packets get lost on battery although it hears the access point well: next to
// each other 23 of 186 failed, with 11 dBm none of 396, and a question took seconds instead of 0.3 s. So full power only where the
// signal is weak, and as the other try when a connection fails. The low value: wifi_power in box_tune.h. Tested in tests/box/test_wifi_power.c.
#pragma once
#include <stdbool.h>

#define WIFI_POWER_FULL 20      // dBm
#define WIFI_POWER_WEAK (-78)   // below this signal full power ...
#define WIFI_POWER_GOOD (-74)   // ... until it is this good again
#define WIFI_POWER_NO_SIGNAL 0  // not known

// low_now: what it is at the moment. rssi: of the access point. failed: connections in a row that did not work, 0 while connected
static inline bool wifi_power_low(bool low_now, int rssi, int failed)
{
    bool low = rssi == WIFI_POWER_NO_SIGNAL || rssi >= WIFI_POWER_GOOD || (rssi >= WIFI_POWER_WEAK && low_now);
    return failed % 2 ? !low : low;
}
