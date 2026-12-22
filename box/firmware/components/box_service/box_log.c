// Kiste: ring buffer for the log in PSRAM. Tests: tests/box/test_log.c
#include "box_service.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"

#define LOG_SIZE BOX_LOG_SIZE
#define LOG_MAGIC 0x4D56424Fu   // "MVBO"
// In PSRAM without initialisation: after a crash the log before it is still there (/lastlog)
typedef struct { uint32_t magic; uint32_t head; uint32_t wrapped; char buf[LOG_SIZE]; } box_log_t;
static EXT_RAM_NOINIT_ATTR box_log_t s_logmem;
static char *s_log;
static size_t s_log_head;
static char *s_prev_log;      // log of the last run, only after a crash/restart
static size_t s_prev_len;
static portMUX_TYPE s_log_lock = portMUX_INITIALIZER_UNLOCKED;
static uint64_t s_log_total;  // bytes written since the start (for box_log_read_since)
static vprintf_like_t s_orig_vprintf;

static int log_vprintf(const char *fmt, va_list args)
{
    char line[256];
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);
    if (n > 0 && s_log) {
        if (n > (int)sizeof(line) - 1) {   // cut off: the line break has to get in anyway
            n = sizeof(line) - 1;
            line[n - 1] = '\n';
        }
        portENTER_CRITICAL(&s_log_lock);
        s_log_total += n;
        for (int i = 0; i < n; i++) {
            s_log[s_log_head++] = line[i];
            if (s_log_head == LOG_SIZE) {
                s_log_head = 0;
                s_logmem.wrapped = 1;
            }
        }
        s_logmem.head = s_log_head;
        portEXIT_CRITICAL(&s_log_lock);
    }
    return s_orig_vprintf(fmt, args);
}

void box_log_capture_start(void)
{
    // Rescue the old log (only if it is plausible and it was no cold start)
    esp_reset_reason_t why = esp_reset_reason();
    if (s_logmem.magic == LOG_MAGIC && s_logmem.head < LOG_SIZE && why != ESP_RST_POWERON && why != ESP_RST_BROWNOUT) {
        s_prev_log = heap_caps_malloc(LOG_SIZE, MALLOC_CAP_SPIRAM);
        if (s_prev_log) {
            if (s_logmem.wrapped) {
                size_t tail = LOG_SIZE - s_logmem.head;
                memcpy(s_prev_log, s_logmem.buf + s_logmem.head, tail);
                memcpy(s_prev_log + tail, s_logmem.buf, s_logmem.head);
                s_prev_len = LOG_SIZE;
            } else {
                memcpy(s_prev_log, s_logmem.buf, s_logmem.head);
                s_prev_len = s_logmem.head;
            }
        }
    }
    s_logmem.magic = LOG_MAGIC;
    s_logmem.head = 0;
    s_logmem.wrapped = 0;
    s_log = s_logmem.buf;
    s_orig_vprintf = esp_log_set_vprintf(log_vprintf);
}

// Returns log text from position *pos (bytes since the start), up to max bytes, and moves *pos on. If *pos has
// dropped out of the ring buffer, it goes on with the oldest byte that is left (gap in the log on the server).
size_t box_log_read_since(uint64_t *pos, char *out, size_t max)
{
    if (!s_log || max == 0) return 0;
    size_t n = 0;
    portENTER_CRITICAL(&s_log_lock);
    uint64_t total = s_log_total;
    uint64_t oldest = total > LOG_SIZE ? total - LOG_SIZE : 0;
    if (*pos < oldest) *pos = oldest;
    if (*pos > total) *pos = total;
    uint64_t avail = total - *pos;
    n = avail < max ? (size_t)avail : max;
    size_t start = (size_t)(*pos % LOG_SIZE);
    size_t first = n < LOG_SIZE - start ? n : LOG_SIZE - start;   // up to the end of the buffer, the rest from the beginning
    memcpy(out, s_log + start, first);
    memcpy(out + first, s_log, n - first);
    portEXIT_CRITICAL(&s_log_lock);
    *pos += n;
    return n;
}

// log of the last run (only after a crash/restart), otherwise NULL
const char *box_log_previous(size_t *len)
{
    *len = s_prev_len;
    return s_prev_log;
}
