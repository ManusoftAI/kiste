#include "local_name.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>

#ifndef LOCAL_NAME_GROUP   // tests ask somebody else
#define LOCAL_NAME_GROUP "224.0.0.251"
#define LOCAL_NAME_PORT 5353
#endif
#define SLICE_MS 100
#define ASK_AGAIN_MS 400   // multicast over Wi-Fi gets lost easily
#define KEEP_S 60
#define KNOWN 4

static pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct { char host[81]; uint32_t ip; int64_t at_ms; } s_known[KNOWN];
static int s_next;

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

bool local_name(const char *host)
{
    const size_t n = strlen(host);
    return n > 6 && strcasecmp(host + n - 6, ".local") == 0;
}

static int question(uint8_t *p, size_t size, const char *host, uint16_t id)
{
    if (strlen(host) + 18 > size) return 0;
    memset(p, 0, 12);
    p[0] = id >> 8, p[1] = id & 255, p[5] = 1;
    uint8_t *out = p + 12;
    while (*host) {
        const size_t len = strcspn(host, ".");
        if (len == 0 || len > 63) return 0;
        *out++ = (uint8_t)len;
        memcpy(out, host, len);
        out += len;
        host += len + (host[len] == '.');
    }
    static const uint8_t end[] = {0, 0, 1, 0x80, 1};   // type A, class IN, "answer me directly"
    memcpy(out, end, sizeof(end));
    return (int)(out - p + sizeof(end));
}

// Reads the name at *at and moves *at behind it. Returns whether it is `want`; *at = 0 if the packet is broken.
static bool name_is(const uint8_t *p, int n, int *at, const char *want)
{
    int i = *at, end = 0;
    bool same = true;
    for (int hops = 0; hops < 32; hops++) {
        if (i >= n) break;
        const int len = p[i];
        if (len == 0) {
            *at = end ? end : i + 1;
            return same && !*want;
        }
        if ((len & 0xC0) == 0xC0) {
            if (i + 1 >= n) break;
            if (!end) end = i + 2;
            i = (len & 0x3F) << 8 | p[i + 1];
            continue;
        }
        if (len > 63 || i + 1 + len > n) break;
        if (same && strcspn(want, ".") == (size_t)len && strncasecmp(want, (const char *)p + i + 1, len) == 0) {
            want += len + (want[len] == '.');
        } else {
            same = false;
        }
        i += 1 + len;
    }
    *at = 0;
    return false;
}

// The address of `host` in this packet
static bool answer(const uint8_t *p, int n, const char *host, uint32_t *ip)
{
    if (n < 12 || !(p[2] & 0x80) || (p[3] & 15)) return false;
    int at = 12;
    for (int q = p[4] << 8 | p[5]; q > 0; q--) {
        name_is(p, n, &at, host);
        if (!at || (at += 4) > n) return false;
    }
    for (int a = (p[6] << 8 | p[7]) + (p[8] << 8 | p[9]) + (p[10] << 8 | p[11]); a > 0; a--) {
        const bool mine = name_is(p, n, &at, host);
        if (!at || at + 10 > n) return false;
        const uint8_t *r = p + at;
        const int len = r[8] << 8 | r[9];
        if ((at += 10 + len) > n) return false;
        if (mine && r[0] == 0 && r[1] == 1 && (r[2] & 0x7F) == 0 && r[3] == 1 && len == 4) {
            memcpy(ip, r + 10, 4);
            if (*ip) return true;
        }
    }
    return false;
}

static bool known(const char *host, uint32_t *ip)
{
    bool ok = false;
    pthread_mutex_lock(&s_mutex);
    for (int i = 0; i < KNOWN && !ok; i++) {
        ok = s_known[i].ip && now_ms() - s_known[i].at_ms < KEEP_S * 1000 && strcasecmp(s_known[i].host, host) == 0;
        if (ok) *ip = s_known[i].ip;
    }
    pthread_mutex_unlock(&s_mutex);
    return ok;
}

static void remember(const char *host, uint32_t ip)
{
    pthread_mutex_lock(&s_mutex);
    int i = 0;
    while (i < KNOWN && strcasecmp(s_known[i].host, host) != 0) i++;
    if (i == KNOWN) i = s_next++ % KNOWN;
    strncpy(s_known[i].host, host, sizeof(s_known[i].host) - 1);
    s_known[i].ip = ip;
    s_known[i].at_ms = now_ms();
    pthread_mutex_unlock(&s_mutex);
}

void local_name_forget(void)
{
    pthread_mutex_lock(&s_mutex);
    memset(s_known, 0, sizeof(s_known));
    pthread_mutex_unlock(&s_mutex);
}

bool local_name_find(const char *host, int timeout_ms, bool (*stop)(void), uint32_t *ip)
{
    if (strlen(host) >= sizeof(s_known[0].host)) return false;
    if (known(host, ip)) return true;
    uint8_t p[512];
    const int len = question(p, sizeof(p), host, (uint16_t)now_ms());
    const int fd = len ? socket(AF_INET, SOCK_DGRAM, 0) : -1;
    if (fd < 0) return false;
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(LOCAL_NAME_PORT)};
    inet_pton(AF_INET, LOCAL_NAME_GROUP, &to.sin_addr);
    uint8_t ask[128];
    memcpy(ask, p, len);
    bool ok = false;
    const int64_t end = now_ms() + timeout_ms;
    int64_t next = 0;
    while (!ok && now_ms() < end && !(stop && stop())) {
        if (now_ms() >= next) {
            sendto(fd, ask, len, 0, (struct sockaddr *)&to, sizeof(to));
            next = now_ms() + ASK_AGAIN_MS;
        }
        struct timeval tv = {.tv_sec = 0, .tv_usec = SLICE_MS * 1000};
        fd_set r;
        FD_ZERO(&r);
        FD_SET(fd, &r);
        if (select(fd + 1, &r, NULL, NULL, &tv) <= 0) continue;
        const int n = (int)recv(fd, p, sizeof(p), 0);
        ok = answer(p, n, host, ip);
    }
    close(fd);
    if (ok) remember(host, *ip);
    return ok;
}

#ifdef ESP_PLATFORM
#include "lwip/api.h"
#include "lwip/ip_addr.h"

// Called by lwIP for every name (CONFIG_LWIP_HOOK_NETCONN_EXT_RESOLVE_CUSTOM). 1 = answered here, also with an error:
// lwIP itself must not ask again, it would believe the wrong device.
int lwip_hook_netconn_external_resolve(const char *name, ip_addr_t *addr, u8_t addrtype, err_t *err)
{
    if (!local_name(name)) return 0;
    uint32_t ip;
    *err = ERR_VAL;
    if (addrtype != NETCONN_DNS_IPV6 && local_name_find(name, 2500, NULL, &ip)) {
        ip_addr_set_ip4_u32_val(*addr, ip);
        *err = ERR_OK;
    }
    return 1;
}
#endif
