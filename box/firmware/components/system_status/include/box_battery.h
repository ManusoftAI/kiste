// Battery level for components in C (from the monitor in system_status)
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Last battery level: percent, voltage in mV, charging. false = no value yet. */
bool box_battery_get(int *percent, int *mv, bool *charging);

// Look for a known Wi-Fi now, whatever the pause (wifi_retry.h). Does nothing while connected.
void box_wifi_search_now(void);
#ifdef __cplusplus
}
#endif
