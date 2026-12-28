// Kiste: log on the microSD as well.
// The ring buffer (48 KB, PSRAM) does not survive off/on and without Wi-Fi never gets to the server. So
// every 10 s (and before deep sleep) a task writes the new text to /sdcard/kiste/log/NNNNNNNN.log,
// NNNNNNNN = start counter (NVS, hex). The status report uploads the files from there, also those of earlier
// starts that have not been on the server yet; how far is in NNNNNNNN.snt. They are deleted by age
// (14 days) and size (50 MB). Without a card everything is as before (upload from the ring buffer).
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "box_service.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "storage_service.h"

static const char *TAG = "sdlog";

#ifndef SDLOG_ROOT
#define SDLOG_ROOT "/sdcard/kiste"
#endif
#define SDLOG_DIR SDLOG_ROOT "/log"
#define SDLOG_EVERY_MS 10000
#define SDLOG_MAX_BYTES (50LL * 1024 * 1024)
#define SDLOG_MAX_AGE_S (14 * 24 * 3600)
#define SDLOG_MAX_OLD 64                  // the upload remembers this many earlier starts with something left

static uint32_t s_boot;                   // this start = file name
static uint64_t s_ring_pos;               // the ring buffer is on the card up to here
static uint32_t s_file_len;               // length of the file of this start
static bool s_active;                     // the card could be used at the last write
static bool s_cleaned;
static SemaphoreHandle_t s_mx;
static uint32_t s_old[SDLOG_MAX_OLD];     // earlier starts with something left to upload (ascending)
static int s_old_n = -1;                  // -1 = not searched yet

uint32_t box_boot_id(void) { return s_boot; }
bool box_sdlog_active(void) { return s_active; }

static void path_of(char *out, size_t len, uint32_t boot, const char *ext)
{
    snprintf(out, len, SDLOG_DIR "/%08lx.%s", (unsigned long)boot, ext);
}

static bool ensure_dir(void)
{
    struct stat st;
    if (stat(SDLOG_DIR, &st) == 0) return true;
    mkdir(SDLOG_ROOT, 0775);
    return mkdir(SDLOG_DIR, 0775) == 0 || errno == EEXIST;
}

static uint32_t read_sent(uint32_t boot)
{
    char p[64];
    path_of(p, sizeof(p), boot, "snt");
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    unsigned long v = 0;
    if (fscanf(f, "%lu", &v) != 1) v = 0;
    fclose(f);
    return (uint32_t)v;
}

static void write_sent(uint32_t boot, uint32_t end)
{
    char p[64];
    path_of(p, sizeof(p), boot, "snt");
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "%lu\n", (unsigned long)end);
    fclose(f);
}

static uint32_t file_len(uint32_t boot)
{
    char p[64];
    struct stat st;
    path_of(p, sizeof(p), boot, "log");
    return stat(p, &st) == 0 ? (uint32_t)st.st_size : 0;
}

// Delete old files: older than 14 days (if the clock is right) or more than 50 MB together, oldest first.
// Only once per start, the card is taken already (lease).
static void cleanup(void)
{
    DIR *d = opendir(SDLOG_DIR);
    if (!d) return;
    enum { MAXF = 512 };
    uint32_t *boots = heap_caps_malloc(MAXF * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    if (!boots) {
        closedir(d);
        return;
    }
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < MAXF) {
        char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".log") != 0) continue;
        boots[n++] = (uint32_t)strtoul(e->d_name, NULL, 16);
    }
    closedir(d);
    for (int i = 1; i < n; i++) {   // sort ascending (insertion sort, only a few files)
        uint32_t v = boots[i];
        int j = i - 1;
        while (j >= 0 && boots[j] > v) {
            boots[j + 1] = boots[j];
            j--;
        }
        boots[j + 1] = v;
    }
    int64_t total = 0;
    for (int i = 0; i < n; i++) total += file_len(boots[i]);
    const time_t now = time(NULL);
    const bool clock_ok = now > 1767225600;   // 2026
    int removed = 0;
    for (int i = 0; i < n; i++) {
        if (boots[i] == s_boot) continue;
        char p[64];
        struct stat st;
        path_of(p, sizeof(p), boots[i], "log");
        if (stat(p, &st) != 0) continue;
        const bool old = clock_ok && st.st_mtime > 0 && now - st.st_mtime > SDLOG_MAX_AGE_S;
        if (!old && total <= SDLOG_MAX_BYTES) break;   // from here on younger and enough space
        total -= st.st_size;
        unlink(p);
        path_of(p, sizeof(p), boots[i], "snt");
        unlink(p);
        removed++;
    }
    free(boots);
    if (removed) ESP_LOGI(TAG, "%d old log files deleted", removed);
}

void box_sdlog_flush(void)
{
    if (!s_mx || xSemaphoreTake(s_mx, pdMS_TO_TICKS(2000)) != pdTRUE) return;
    storage_service_lease_t lease = {0};
    if (storage_service_acquire(&lease) != ESP_OK) {   // no card, or unmounted for USB
        s_active = false;
        xSemaphoreGive(s_mx);
        return;
    }
    bool ok = ensure_dir();
    if (ok && !s_cleaned) {
        s_cleaned = true;
        cleanup();
        s_file_len = file_len(s_boot);   // after flashing the counter starts again, and the card may have this number already
    }
    char p[64];
    path_of(p, sizeof(p), s_boot, "log");
    FILE *f = ok ? fopen(p, "a") : NULL;
    if (f) {
        static char buf[4096];   // only this task or before deep sleep, both under s_mx
        size_t n;
        while ((n = box_log_read_since(&s_ring_pos, buf, sizeof(buf))) > 0) {
            if (fwrite(buf, 1, n, f) != n) {
                ok = false;
                break;
            }
            s_file_len += n;
        }
        fclose(f);
    } else {
        ok = false;
    }
    storage_service_release(&lease);
    s_active = ok;
    xSemaphoreGive(s_mx);
}

static void sdlog_task(void *arg)
{
    for (;;) {
        box_sdlog_flush();
        vTaskDelay(pdMS_TO_TICKS(SDLOG_EVERY_MS));
    }
}

void box_sdlog_start(void)
{
    if (s_mx) return;
    s_mx = xSemaphoreCreateMutex();
    nvs_handle_t h;
    if (nvs_open("box", NVS_READWRITE, &h) == ESP_OK) {
        uint32_t n = 0;
        nvs_get_u32(h, "bootcnt", &n);
        s_boot = n + 1;
        nvs_set_u32(h, "bootcnt", s_boot);
        nvs_commit(h);
        nvs_close(h);
    }
    // internal stack: file system and SD driver
    if (xTaskCreatePinnedToCore(sdlog_task, "box_sdlog", 4096, NULL, 2, NULL, 0) != pdPASS)
        ESP_LOGE(TAG, "no memory for the log on the microSD");
}

// Find earlier starts whose log is not (completely) on the server yet. The card is taken (lease).
static void find_old(void)
{
    s_old_n = 0;
    DIR *d = opendir(SDLOG_DIR);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".log") != 0) continue;
        uint32_t b = (uint32_t)strtoul(e->d_name, NULL, 16);
        if (b == s_boot || read_sent(b) >= file_len(b)) continue;
        int i = s_old_n < SDLOG_MAX_OLD ? s_old_n++ : SDLOG_MAX_OLD - 1;   // full: the youngest drop out
        while (i > 0 && s_old[i - 1] > b) {
            s_old[i] = s_old[i - 1];
            i--;
        }
        s_old[i] = b;
    }
    closedir(d);
    if (s_old_n) ESP_LOGI(TAG, "%d earlier logs not on the server yet", s_old_n);
}

size_t box_sdlog_next(uint32_t *boot, uint32_t *pos, char *out, size_t max)
{
    if (!s_active || !s_mx || xSemaphoreTake(s_mx, pdMS_TO_TICKS(2000)) != pdTRUE) return 0;
    storage_service_lease_t lease = {0};
    size_t n = 0;
    if (storage_service_acquire(&lease) == ESP_OK) {
        if (s_old_n < 0) find_old();
        for (;;) {
            const bool old = s_old_n > 0;
            const uint32_t b = old ? s_old[0] : s_boot;
            const uint32_t sent = read_sent(b);
            const uint32_t len = old ? file_len(b) : s_file_len;
            if (sent < len) {
                char p[64];
                path_of(p, sizeof(p), b, "log");
                FILE *f = fopen(p, "r");
                if (f && fseek(f, (long)sent, SEEK_SET) == 0) {
                    n = fread(out, 1, max, f);
                    *boot = b;
                    *pos = sent;
                }
                if (f) fclose(f);
                if (n > 0 || !old) break;
            }
            if (!old) break;
            memmove(&s_old[0], &s_old[1], sizeof(s_old[0]) * (size_t)(s_old_n - 1));   // done, next one
            s_old_n--;
        }
        storage_service_release(&lease);
    }
    xSemaphoreGive(s_mx);
    return n;
}

void box_sdlog_sent(uint32_t boot, uint32_t end)
{
    if (!s_mx || xSemaphoreTake(s_mx, pdMS_TO_TICKS(2000)) != pdTRUE) return;
    storage_service_lease_t lease = {0};
    if (storage_service_acquire(&lease) == ESP_OK) {
        write_sent(boot, end);
        storage_service_release(&lease);
    }
    xSemaphoreGive(s_mx);
}
