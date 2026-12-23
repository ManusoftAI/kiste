// Names on .local (local_name.c) against a fake responder on this computer
#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static int s_port;
#define LOCAL_NAME_GROUP "127.0.0.1"
#define LOCAL_NAME_PORT s_port
#include "../../box/firmware/components/box_service/local_name.c"

static int s_fail, s_calls;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
static bool third(void) { return ++s_calls >= 3; }

static enum { LIAR_FIRST, LIAR_ONLY, SILENT, LATE } s_mode;
static volatile int s_asked;
#define A(ip4) "\x00\x01\x80\x01\x00\x00\x00\x0a\x00\x04" ip4
static size_t put(uint8_t *p, const uint8_t *ask, int n, const char *rest, size_t rest_n)
{
    memcpy(p, ask, n);
    p[2] = 0x84, p[7] = 1;
    memcpy(p + n, rest, rest_n);
    return n + rest_n;
}
static void *responder(void *arg)
{
    const int fd = *(int *)arg;
    for (;;) {
        uint8_t q[256], p[512];
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        const int n = (int)recvfrom(fd, q, sizeof(q), 0, (struct sockaddr *)&from, &fl);
        if (n <= 0) return NULL;
        s_asked++;
        // Some devices answer every question like this, with their own name (recorded from a real one)
        static const char liar[] = "\x0c" "192-168-2-42\xc0\x14" A("\xc0\xa8\x01\x2a");
        static const char mac[] = "\xc0\x0c" A("\xc0\xa8\x01\x59");
        if (s_mode == LIAR_FIRST || s_mode == LIAR_ONLY) sendto(fd, p, put(p, q, n, liar, sizeof(liar) - 1), 0, (void *)&from, fl);
        if (s_mode == LIAR_FIRST || (s_mode == LATE && s_asked == 3)) sendto(fd, p, put(p, q, n, mac, sizeof(mac) - 1), 0, (void *)&from, fl);
    }
}

int main(void)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof(a);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (bind(fd, (struct sockaddr *)&a, len) != 0 || getsockname(fd, (struct sockaddr *)&a, &len) != 0) return 2;
    s_port = ntohs(a.sin_port);
    pthread_t t;
    pthread_create(&t, NULL, responder, &fd);

    CHECK(local_name("Mac.local") && local_name("a.LOCAL") && !local_name(".local") && !local_name("mac.lan") && !local_name(""));
    uint32_t ip = 0;
    CHECK(local_name_find("MacBook.local", 1000, NULL, &ip) && ip == inet_addr("192.168.1.89"));   // not the first one
    const int asked = s_asked;
    ip = 0;
    CHECK(local_name_find("macbook.LOCAL", 1000, NULL, &ip) && ip == inet_addr("192.168.1.89") && s_asked == asked);   // remembered
    local_name_forget();
    s_mode = LIAR_ONLY;
    int64_t t0 = now_ms();
    CHECK(!local_name_find("MacBook.local", 600, NULL, &ip) && now_ms() - t0 >= 550 && now_ms() - t0 < 1000);
    s_mode = LATE, s_asked = 0;
    CHECK(local_name_find("MacBook.local", 3000, NULL, &ip) && s_asked == 3);    // two questions got lost
    local_name_forget();
    s_mode = SILENT;
    t0 = now_ms();
    CHECK(!local_name_find("MacBook.local", 5000, third, &ip) && now_ms() - t0 < 600);   // key pressed
    char far[100];
    memset(far, 'a', 99), strcpy(far + 93, ".local");
    CHECK(!local_name_find(far, 200, NULL, &ip) && !local_name_find("a..local", 200, NULL, &ip));

    // Broken packets: every shortening and every flipped byte, and references in a circle (the address sanitizer watches)
    uint8_t q[128], p[512];
    const int n = question(q, sizeof(q), "MacBook.local", 7);
    const int full = (int)put(p, q, n, "\xc0\x0c" A("\xc0\xa8\x01\x59"), 16);
    CHECK(answer(p, full, "MacBook.local", &ip) && !answer(p, full, "MacBoo.local", &ip) && !answer(p, full, "MacBook.local.x", &ip));
    for (int i = 0; i < full; i++) {
        uint8_t *cut = malloc(i ? i : 1);
        memcpy(cut, p, i);
        CHECK(!answer(cut, i, "MacBook.local", &ip));
        free(cut);
        for (int v = 0; v < 256; v++) {
            uint8_t *bad = malloc(full);
            memcpy(bad, p, full);
            bad[i] = (uint8_t)v;
            answer(bad, full, "MacBook.local", &ip);
            free(bad);
        }
    }
    p[n] = 0xC0, p[n + 1] = (uint8_t)n;
    CHECK(!answer(p, full, "MacBook.local", &ip));
    printf("Names on .local: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
