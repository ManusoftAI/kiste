// When the box transmits with full power (wifi_power.h)
#include <stdio.h>
#include "wifi_power.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    CHECK(wifi_power_low(true, -30, 0) && wifi_power_low(false, -65, 0) && wifi_power_low(false, -74, 0));
    CHECK(!wifi_power_low(true, -79, 0) && !wifi_power_low(false, -90, 0));   // far away it needs all it has
    CHECK(wifi_power_low(true, -76, 0) && !wifi_power_low(false, -76, 0));    // in between nothing changes, no going to and fro
    CHECK(wifi_power_low(false, WIFI_POWER_NO_SIGNAL, 0));                    // before the first scan
    // A connection fails: the next try with the other one, whichever was first
    CHECK(wifi_power_low(true, -60, 0) && !wifi_power_low(true, -60, 1) && wifi_power_low(false, -60, 2) && !wifi_power_low(true, -60, 3));
    CHECK(!wifi_power_low(true, -85, 0) && wifi_power_low(false, -85, 1));
    CHECK(wifi_power_low(false, -60, 0));   // connected with full power, good signal: low again
    printf("Wi-Fi power: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
