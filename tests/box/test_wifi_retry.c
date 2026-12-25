// How often the box looks for Wi-Fi (wifi_retry.h)
#include <stdio.h>
#include "wifi_retry.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

static int searches(uint32_t from_s, uint32_t to_s, bool on_battery)
{
    uint32_t pause = 0;
    int n = 0;
    for (uint64_t ms = 0; ms < to_s * 1000ULL; ms += pause) {
        n += ms >= from_s * 1000ULL;
        pause = wifi_retry_ms(pause, (uint32_t)(ms / 1000), on_battery);
        if (pause < 4000 || pause > 60000) { CHECK(!"pause out of range"); return n; }
    }
    return n;
}

int main(void)
{
    CHECK(wifi_retry_ms(0, 0, true) == 4000 && wifi_retry_ms(4000, 4, true) == 8000 && wifi_retry_ms(8000, 12, true) == 10000);
    CHECK(searches(0, 60, true) == searches(0, 60, false) && searches(0, 60, true) >= 7);   // at first as often as on the cable
    CHECK(searches(0, 3600, false) > 350);
    CHECK(searches(600, 3600, true) <= 50);
    CHECK(wifi_retry_ms(0, wifi_retry_used(1800), true) == 20000);   // display on: after the search at once, slowly again
    CHECK(wifi_retry_used(10) == 10);
    printf("Wi-Fi search: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
