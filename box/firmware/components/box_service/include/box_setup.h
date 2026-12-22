// Setup from a phone or computer: the box opens its own Wi-Fi for a few minutes and shows a page in the browser.
// Runs only while the setup screen is open (Settings/ui/SetupPage.cpp).
#pragma once
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SETUP_OFF = 0,
    SETUP_STARTING,     // looks for networks first, that would not work later
    SETUP_AP,           // own Wi-Fi, everybody who knows its password may change the settings
    SETUP_LAN,          // page in the current network, only with the code from the display
    SETUP_FAILED,
    SETUP_DONE,         // finished on the page
} setup_mode_t;

typedef struct {
    setup_mode_t mode;
    char ssid[33], pwd[12];   // SETUP_AP
    char code[8];
    char ip[16];
    bool joined;              // a phone is connected to the own Wi-Fi
    int left_s;
} setup_info_t;

bool box_setup_start(bool own_wifi);   // also switches between the two. false = the box is still starting
void box_setup_stop(void);             // restarts the box if WireGuard was changed
void box_setup_set_closed_cb(void (*cb)(void));   // closed without a restart: servers may have changed
void box_setup_get(setup_info_t *out);
bool box_setup_active(void);
bool box_setup_requested(void);        // true once after `kiste box` has put on the firmware: open the setup, also with settings

void box_setup_register(void *httpd);  // box_service.c

#ifdef __cplusplus
}
#endif
