// Ring buffer for the log (box_log.c) and log on the microSD (box_sdlog.c), card = folder
#include "idf_stub.h"
#include <utime.h>
static esp_reset_reason_t s_why = ESP_RST_POWERON;
static vprintf_like_t s_hook;
static uint32_t s_nvs_boot;
static time_t s_time = 1798000000;
static bool s_card = true;
static int quiet(const char *f, va_list a) { return 0; }
vprintf_like_t esp_log_set_vprintf(vprintf_like_t f) { s_hook = f; return quiet; }
esp_reset_reason_t esp_reset_reason(void) { return s_why; }
void sim_log(char l, const char *t, const char *f, ...) {}
void sim_advance(int64_t us) {}
int64_t esp_timer_get_time(void) { return 0; }
time_t sim_time(time_t *t) { return s_time; }
int sim_task_create(void (*fn)(void *), const char *name, TaskHandle_t *out) { return pdPASS; }
esp_err_t nvs_open(const char *ns, int m, nvs_handle_t *h) { *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) {}
esp_err_t nvs_commit(nvs_handle_t h) { return ESP_OK; }
esp_err_t nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v) { *v = s_nvs_boot; return ESP_OK; }
esp_err_t nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v) { s_nvs_boot = v; return ESP_OK; }
esp_err_t storage_service_acquire(storage_service_lease_t *l) { return s_card ? ESP_OK : ESP_FAIL; }
void storage_service_release(storage_service_lease_t *l) {}
#include "../../box/firmware/components/box_service/box_log.c"
#undef TAG
#include "../../box/firmware/components/box_service/box_sdlog.c"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
static void say(const char *f, ...) { va_list a; va_start(a, f); s_hook(f, a); va_end(a); }
static void restart(esp_reset_reason_t why)   // ring buffer and card stay, the rest starts anew
{
    s_why = why;
    s_log_total = 0; s_log_head = 0; s_prev_log = NULL; s_prev_len = 0;
    s_ring_pos = 0; s_file_len = 0; s_active = s_cleaned = false; s_mx = NULL; s_old_n = -1;
    box_log_capture_start();
    box_sdlog_start();
}

int main(void)
{
    char dir[] = "/tmp/kiste-log-XXXXXX", cmd[80];
    if (!mkdtemp(dir) || chdir(dir) != 0) return 2;
    mkdir("sdcard", 0755);
    static char out[BOX_LOG_SIZE + 1];
    uint64_t pos = 0;
    CHECK(box_log_read_since(&pos, out, 100) == 0);   // before the start
    restart(ESP_RST_POWERON);
    size_t n;
    CHECK(box_log_previous(&n) == NULL);

    // Ring buffer: read in pieces, overflow, line too long
    say("Hallo %d\n", 1);
    CHECK(box_log_read_since(&pos, out, 5) == 5 && memcmp(out, "Hallo", 5) == 0);
    CHECK(box_log_read_since(&pos, out, 100) == 3 && memcmp(out, " 1\n", 3) == 0 && pos == 8);
    CHECK(box_log_read_since(&pos, out, 100) == 0);
    say("%0300d\n", 7);
    n = box_log_read_since(&pos, out, sizeof(out));
    CHECK(n == 255 && out[n - 1] == '\n');
    for (int i = 0; i < 5000; i++) say("Zeile %06d\n", i);   // 65 KB in 48 KB
    pos = 0;
    n = box_log_read_since(&pos, out, BOX_LOG_SIZE);
    CHECK(n == BOX_LOG_SIZE && memcmp(out + n - 13, "Zeile 004999\n", 13) == 0 && pos == s_log_total);
    pos = s_log_total + 999;
    CHECK(box_log_read_since(&pos, out, 10) == 0 && pos == s_log_total);

    // Crash: the log of the last run is there, in the right order; not after a cold start
    restart(ESP_RST_PANIC);
    const char *prev = box_log_previous(&n);
    CHECK(prev && n == BOX_LOG_SIZE && memcmp(prev + n - 13, "Zeile 004999\n", 13) == 0);
    say("kurz\n");
    restart(ESP_RST_PANIC);
    prev = box_log_previous(&n);
    CHECK(prev && n == 5 && memcmp(prev, "kurz\n", 5) == 0);
    restart(ESP_RST_POWERON);
    CHECK(box_log_previous(&n) == NULL);

    // microSD: write, upload, remember how far
    uint32_t boot, sd;
    const uint32_t first = box_boot_id();
    say("eins\n");
    CHECK(!box_sdlog_active() && box_sdlog_next(&boot, &sd, out, 100) == 0);
    box_sdlog_flush();
    CHECK(box_sdlog_active());
    CHECK(box_sdlog_next(&boot, &sd, out, 100) == 5 && boot == first && sd == 0 && memcmp(out, "eins\n", 5) == 0);
    CHECK(box_sdlog_next(&boot, &sd, out, 100) == 5);   // not confirmed: the same once more
    box_sdlog_sent(boot, 5);
    CHECK(box_sdlog_next(&boot, &sd, out, 100) == 0);
    say("zwei\n");
    box_sdlog_flush();

    // Restart with something left: first the old, then the new
    restart(ESP_RST_POWERON);
    say("neu\n");
    box_sdlog_flush();
    CHECK(box_sdlog_next(&boot, &sd, out, 100) == 5 && boot == first && sd == 5 && memcmp(out, "zwei\n", 5) == 0);
    box_sdlog_sent(boot, 10);
    CHECK(box_sdlog_next(&boot, &sd, out, 100) == 4 && boot == first + 1 && memcmp(out, "neu\n", 4) == 0);

    // Card gone and back: nothing is missing
    s_card = false;
    say("offline\n");
    box_sdlog_flush();
    CHECK(!box_sdlog_active() && box_sdlog_next(&boot, &sd, out, 100) == 0);
    s_card = true;
    box_sdlog_flush();
    CHECK(box_sdlog_next(&boot, &sd, out, 100) == 12 && memcmp(out, "neu\noffline\n", 12) == 0);

    // Flashed over USB: the counter starts again, and the card already has a log with this number
    box_sdlog_sent(boot, 12);
    s_nvs_boot = first;
    restart(ESP_RST_POWERON);
    say("again\n");
    box_sdlog_flush();
    CHECK(box_sdlog_next(&boot, &sd, out, 100) == 6 && boot == first + 1 && sd == 12 && memcmp(out, "again\n", 6) == 0);
    box_sdlog_sent(boot, 18);

    // Cleaning up: only old files, never the current start, not with a wrong clock
    struct utimbuf old = {s_time - SDLOG_MAX_AGE_S - 60, s_time - SDLOG_MAX_AGE_S - 60}, recent = {s_time, s_time};
    char p[64], p2[64];
    path_of(p, sizeof(p), first, "log");
    path_of(p2, sizeof(p2), first + 1, "log");
    utime(p, &old);
    utime(p2, &recent);
    time_t real = s_time;
    s_time = 1000;
    restart(ESP_RST_POWERON);
    box_sdlog_flush();
    CHECK(access(p, F_OK) == 0);
    s_time = real;
    restart(ESP_RST_POWERON);
    box_sdlog_flush();
    CHECK(access(p, F_OK) != 0 && access(p2, F_OK) == 0);

    // Very many earlier starts: the oldest first, the order stays
    for (uint32_t b = 1000; b < 1100; b++) {
        path_of(p, sizeof(p), b, "log");
        FILE *f = fopen(p, "w");
        fputs("x\n", f);
        fclose(f);
    }
    s_nvs_boot = 5000;
    restart(ESP_RST_POWERON);
    box_sdlog_flush();
    uint32_t last = 0;
    int seen = 0;
    while (box_sdlog_next(&boot, &sd, out, 100) > 0 && boot != box_boot_id() && seen < 200) {
        CHECK(boot > last);
        last = boot;
        box_sdlog_sent(boot, file_len(boot));
        seen++;
    }
    CHECK(seen >= SDLOG_MAX_OLD - 1 && seen <= SDLOG_MAX_OLD);

    snprintf(cmd, sizeof(cmd), "rm -r -- '%s'", dir);
    if (chdir("/") != 0 || system(cmd) != 0) s_fail++;
    printf("Log: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
