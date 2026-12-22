// Finds computers by their name on .local (mDNS). lwIP can do that too, but believes the first answer whatever name it is
// for, and there are devices that answer every question with their own address. Used by every connection of the box
// through a hook in lwIP, and by net_probe() beforehand, because only here a key press ends the waiting.
// Tests: tests/box/test_local_name.c
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool local_name(const char *host);   // ends in .local
// IPv4 in network byte order. Remembered for a minute. stop() (may be NULL) is asked every 100 ms.
bool local_name_find(const char *host, int timeout_ms, bool (*stop)(void), uint32_t *ip);
void local_name_forget(void);        // other network

#ifdef __cplusplus
}
#endif
