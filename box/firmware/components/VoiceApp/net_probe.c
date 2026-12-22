#include "net_probe.h"
#include "local_name.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>

#define SLICE_MS 100

probe_t net_probe(const char *url, int timeout_ms, bool (*stop)(void))
{
    // Only http://a.b.c.d[:port] and names on .local: others would need DNS, which blocks itself
    char host[81] = "";
    int port = 80;
    sscanf(url, "http://%80[^:/]:%d", host, &port);
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    if (local_name(host)) {
        uint32_t ip;
        if (!local_name_find(host, timeout_ms, stop, &ip)) return stop && stop() ? PROBE_STOPPED : PROBE_TIMEOUT;
        memcpy(&to.sin_addr, &ip, sizeof(ip));
    } else if (inet_pton(AF_INET, host, &to.sin_addr) != 1) {
        return PROBE_OK;
    }
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return PROBE_OK;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    probe_t res = PROBE_TIMEOUT;
    if (connect(fd, (struct sockaddr *)&to, sizeof(to)) == 0) {
        res = PROBE_OK;
    } else if (errno != EINPROGRESS) {
        res = PROBE_REFUSED;
    } else {
        for (int left = timeout_ms; left > 0; left -= SLICE_MS) {
            if (stop && stop()) {
                res = PROBE_STOPPED;
                break;
            }
            const int ms = left < SLICE_MS ? left : SLICE_MS;
            struct timeval tv = {.tv_sec = 0, .tv_usec = ms * 1000};
            fd_set w, e;
            FD_ZERO(&w);
            FD_ZERO(&e);
            FD_SET(fd, &w);
            FD_SET(fd, &e);
            if (select(fd + 1, NULL, &w, &e, &tv) > 0) {
                int err = 0;
                socklen_t n = sizeof(err);
                res = getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &n) == 0 && err == 0 ? PROBE_OK : PROBE_REFUSED;
                break;
            }
        }
    }
    close(fd);
    return res;
}
