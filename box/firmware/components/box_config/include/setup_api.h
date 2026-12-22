// What the setup page may ask for, without the web server around it. Tests: tests/box/test_config.c
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

// The same over USB, for `kiste box` on the computer: lines "KISTE {json}", the log of the box comes in between. Takes one
// byte, returns the JSON as soon as such a line is complete, otherwise NULL.
typedef struct {
    char line[1024];
    size_t n;
    bool too_long;
} setup_usb_t;
char *setup_usb_byte(setup_usb_t *u, char c);

// Everything stored, for the page. Never contains a password, token or key, only whether there is one.
cJSON *setup_state(void);
// {"op": "net_set", ...}. NULL = done, otherwise a short code that the page translates.
const char *setup_change(const cJSON *req);
// Address and token for "test the connection": what was typed, or the stored token of server "index"
const char *setup_server_from(const cJSON *req, char *url, size_t url_n, char *token, size_t token_n);
// Captive portal: answers every DNS question with this address (network byte order). Length of the reply, 0 = none.
int setup_dns_reply(unsigned char *pkt, int len, int max, const unsigned char ip[4]);
// Constant time, so that the time taken does not tell how much of a code was right
bool setup_equal(const char *a, const char *b);

// May this request in? In the own Wi-Fi its password was the check, everywhere else the code from the screen counts.
// sent: header X-Kiste, NULL = not there. Always needed: other web pages open on the phone cannot send it.
#define SETUP_MAX_WRONG 10   // then no code is right any more until the setup is opened again
bool setup_let_in(const char *sent, const char *code, bool own_wifi, int *wrong);
// Does the peer sit in the Wi-Fi of the box (192.168.4.x)? sta: address of the box in the other network, 0 = none.
// All in network byte order.
bool setup_own_wifi(uint32_t peer, uint32_t sta);

#ifdef __cplusplus
}
#endif
