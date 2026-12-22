#pragma once
// Does the server accept connections? Unlike esp_http_client_open() this can be stopped: without an answer (Wi-Fi stuck,
// server off) that one blocks for several seconds, and for so long the talk key had no effect. Tests: test_probe.c
#include <stdbool.h>

typedef enum {
    PROBE_OK,        // reachable (or cannot be checked: then just connect)
    PROBE_REFUSED,   // refused at once, or no way to get there
    PROBE_TIMEOUT,
    PROBE_STOPPED,   // stop() sagt Schluss
} probe_t;

probe_t net_probe(const char *url, int timeout_ms, bool (*stop)(void));
