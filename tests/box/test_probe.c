// Connection probe (net_probe.c) against real sockets on this computer
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "net_probe.h"

static int s_fail, s_calls;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
static bool never(void) { return false; }
static bool third(void) { return ++s_calls >= 3; }
static int ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static int open_fds(void) { int n = 0; for (int i = 0; i < 64; i++) n += dup2(i, i) >= 0; return n; }

int main(void)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof(a);
    int l = socket(AF_INET, SOCK_STREAM, 0);
    if (bind(l, (struct sockaddr *)&a, len) != 0 || getsockname(l, (struct sockaddr *)&a, &len) != 0) return 2;
    char url[64];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d", ntohs(a.sin_port));
    const int fds = open_fds();
    CHECK(net_probe(url, 1000, NULL) == PROBE_REFUSED);       // taken, but nobody accepts
    listen(l, 0);
    int t = ms();
    CHECK(net_probe(url, 1000, never) == PROBE_OK && ms() - t < 200);
    // Fill the queue of the server: the next SYN gets no answer, as when the Wi-Fi is stuck
    int c[8];
    for (int i = 0; i < 8; i++) {
        c[i] = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
        (void)!connect(c[i], (struct sockaddr *)&a, len);
    }
    usleep(50000);
    t = ms();
    CHECK(net_probe(url, 500, never) == PROBE_TIMEOUT);
    CHECK(ms() - t >= 450 && ms() - t < 1500);
    t = ms();
    CHECK(net_probe(url, 10000, third) == PROBE_STOPPED);     // key pressed
    CHECK(ms() - t < 1000);
    for (int i = 0; i < 8; i++) close(c[i]);
    CHECK(net_probe("http://server.lan:80", 100, NULL) == PROBE_OK);   // name: cannot be checked
    CHECK(net_probe("", 100, NULL) == PROBE_OK && net_probe("http://1.2.3:80", 100, NULL) == PROBE_OK);
    CHECK(open_fds() == fds);                                  // no socket stays open
    printf("Connection probe: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
