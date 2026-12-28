// Queue of recordings on the microSD, see rec_queue.h
#include "rec_queue.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "storage_service.h"

static const char *TAG = "rqueue";

#ifndef RQ_ROOT   // the tests on the PC (tests/box) use a folder of their own
#define RQ_ROOT "/sdcard"
#endif
#define RQ_DIR RQ_ROOT "/kiste/queue"
#define RING_SAMPLES (256 * 1024)         // 16 s of buffer in case the card hangs for a moment (512 KB PSRAM)
#define WRITE_SAMPLES 4096                // 8 KB for each fwrite
#define SYNC_SAMPLES RQ_RATE              // make the recording safe every second (size in the directory)

static volatile int s_count = -1;         // -1 = not read yet
static int s_server = 1;                  // only recordings for this one count and get out
static storage_service_lease_t s_rec_lease, s_read_lease;

// recording
static int16_t *s_ring;
static volatile size_t s_head, s_tail;    // written / on the card (samples, running)
static volatile bool s_rec_err;
static size_t s_synced;                  // safe up to here
static FILE *s_rec_f;
static char s_rec_id[40];
static TaskHandle_t s_writer;
static SemaphoreHandle_t s_wmx;         // the writer holds it while it writes

// Sending
static FILE *s_read_f;

int rq_count(void) { return s_count < 0 ? 0 : s_count; }

static void path_of(char *out, size_t len, const char *id, const char *ext)
{
    snprintf(out, len, RQ_DIR "/%s.%s", id, ext);
}

static bool ensure_dir(void)
{
    struct stat st;
    if (stat(RQ_DIR, &st) == 0) return true;
    mkdir(RQ_ROOT "/kiste", 0775);
    return mkdir(RQ_DIR, 0775) == 0 || errno == EEXIST;
}

static void wav_header(uint8_t *h, uint32_t samples)
{
    uint32_t data = samples * 2, riff = 36 + data, rate = RQ_RATE, byte_rate = RQ_RATE * 2, fmt_len = 16;
    uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
    memcpy(h, "RIFF", 4);
    memcpy(h + 4, &riff, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    memcpy(h + 16, &fmt_len, 4);
    memcpy(h + 20, &pcm, 2);
    memcpy(h + 22, &ch, 2);
    memcpy(h + 24, &rate, 4);
    memcpy(h + 28, &byte_rate, 4);
    memcpy(h + 32, &align, 2);
    memcpy(h + 34, &bits, 2);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &data, 4);
}

static bool fix_header(FILE *f, uint32_t samples)
{
    uint8_t h[44];
    wav_header(h, samples);
    return fseek(f, 0, SEEK_SET) == 0 && fwrite(h, 1, 44, f) == 44;
}

static bool write_meta(const rq_item_t *m)
{
    char p[96];
    path_of(p, sizeof(p), m->id, "json");
    FILE *f = fopen(p, "w");
    if (!f) return false;
    fprintf(f, "{\"t\":%lld,\"cut\":\"%s\",\"heard\":%d,\"srv\":%d,\"mode\":%d,\"about\":\"%s\"}\n", (long long)m->recorded_at, m->cut,
            m->cut_heard, m->server ? m->server : 1, m->mode, m->about);
    return fclose(f) == 0;
}

static void read_meta(rq_item_t *m)
{
    m->server = 1;   // not given: from the time when there was only one server
    char p[96], buf[256] = {0};
    path_of(p, sizeof(p), m->id, "json");
    FILE *f = fopen(p, "r");
    if (!f) return;
    fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    cJSON *j = cJSON_Parse(buf);
    const cJSON *t = cJSON_GetObjectItem(j, "t");
    const char *cut = cJSON_GetStringValue(cJSON_GetObjectItem(j, "cut"));
    const cJSON *heard = cJSON_GetObjectItem(j, "heard");
    if (cJSON_IsNumber(t)) m->recorded_at = (int64_t)t->valuedouble;
    if (cut) strlcpy(m->cut, cut, sizeof(m->cut));
    const char *about = cJSON_GetStringValue(cJSON_GetObjectItem(j, "about"));
    if (about) strlcpy(m->about, about, sizeof(m->about));
    if (cJSON_IsNumber(heard)) m->cut_heard = heard->valueint;
    const cJSON *srv = cJSON_GetObjectItem(j, "srv");
    if (cJSON_IsNumber(srv)) m->server = srv->valueint;
    const cJSON *mode = cJSON_GetObjectItem(j, "mode");
    if (cJSON_IsNumber(mode)) m->mode = mode->valueint;
    cJSON_Delete(j);
}

static bool is_id(const char *name, size_t len)
{
    if (len != 36) return false;
    for (size_t i = 0; i < len; i++) {
        char c = name[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '-')) return false;
    }
    return true;
}

static void remove_files(const char *id)
{
    char p[96];
    path_of(p, sizeof(p), id, "wav");
    unlink(p);
    path_of(p, sizeof(p), id, "part");
    unlink(p);
    path_of(p, sizeof(p), id, "json");
    unlink(p);
}

static bool put_aside(const char *id)   // out of the queue, but still on the card
{
    char p[96], q[96];
    path_of(p, sizeof(p), id, "wav");
    path_of(q, sizeof(q), id, "bad");
    return rename(p, q) == 0;
}

// File that broke off while recording (battery empty, crash): repair the header from the file size and put it
// into the queue; too short = delete. If that does not work it stays, and the next start tries again
static void salvage(const char *id)
{
    char p[96], q[96];
    path_of(p, sizeof(p), id, "part");
    struct stat st;
    if (stat(p, &st) != 0) return;
    uint32_t samples = st.st_size > 44 ? (uint32_t)((st.st_size - 44) / 2) : 0;
    if (samples < RQ_RATE / 2) {
        ESP_LOGW(TAG, "recording %s broke off and is too short (%ld bytes), deleted", id, (long)st.st_size);
        remove_files(id);
        return;
    }
    FILE *f = fopen(p, "r+");
    bool ok = f && fix_header(f, samples);
    if (f) fclose(f);
    path_of(q, sizeof(q), id, "wav");
    if (ok && rename(p, q) == 0) {
        ESP_LOGW(TAG, "recording %s broke off, rescued (%lu ms)", id, (unsigned long)(samples / 16));
    } else {
        ESP_LOGE(TAG, "recording %s broke off, cannot be rescued right now", id);
    }
}

// Sent, but a worn out card does not delete any more: without this list the oldest one would be sent over and over.
static uint32_t s_stuck[64];   // the last 8 digits of their IDs
static int s_stuck_n;
static uint32_t id_end(const char *id) { char d[9]; strlcpy(d, id + 28, sizeof(d)); return strtoul(d, NULL, 16); }

static bool is_wav(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || strcasecmp(dot, ".wav") != 0 || !is_id(name, (size_t)(dot - name))) return false;
    for (int i = 0; i < s_stuck_n && i < 64; i++) {
        if (s_stuck[i] == id_end(name)) return false;
    }
    return true;
}

static int count_own(DIR *d)
{
    int n = 0, other = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!is_wav(e->d_name)) continue;
        rq_item_t it = {0};
        strlcpy(it.id, e->d_name, 37);
        read_meta(&it);
        if (it.server == s_server) n++; else other++;
    }
    if (other) ESP_LOGI(TAG, "%d recording(s) belong to another server", other);
    return n;
}

void rq_set_server(int id)
{
    s_server = id;
    storage_service_lease_t lease = {0};
    if (s_count < 0 || storage_service_acquire(&lease) != ESP_OK) return;   // rq_init counts
    DIR *d = opendir(RQ_DIR);
    s_count = d ? count_own(d) : 0;
    if (d) closedir(d);
    storage_service_release(&lease);
}

void rq_init(void)
{
    storage_service_lease_t lease = {0};
    if (storage_service_acquire(&lease) != ESP_OK) {
        ESP_LOGI(TAG, "no microSD: recordings stay in RAM (max. 60 s, no queue)");
        return;
    }
    int n = 0;
    DIR *d = ensure_dir() ? opendir(RQ_DIR) : NULL;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            char *dot = strrchr(e->d_name, '.');
            if (!dot || !is_id(e->d_name, (size_t)(dot - e->d_name))) continue;
            char id[40];
            strlcpy(id, e->d_name, (size_t)(dot - e->d_name) + 1);
            if (strcasecmp(dot, ".part") == 0) {
                salvage(id);   // renamed, readdir may not count it any more: count again below
            }
        }
        rewinddir(d);
        n = count_own(d);
        closedir(d);
    }
    storage_service_release(&lease);
    s_count = n;
    if (n) ESP_LOGI(TAG, "%d recording(s) wait to be sent", n);
}

// Writes the ring to the card; f belongs to the caller, who holds s_wmx
static void drain(FILE *f)
{
    while (f && s_tail < s_head && !s_rec_err) {
        size_t at = s_tail % RING_SAMPLES;
        size_t n = s_head - s_tail;
        if (n > RING_SAMPLES - at) n = RING_SAMPLES - at;   // up to the end of the ring
        if (n > WRITE_SAMPLES) n = WRITE_SAMPLES;
        if (fwrite(s_ring + at, 2, n, f) != n) {
            ESP_LOGE(TAG, "writing to the card failed");
            s_rec_err = true;
            break;
        }
        s_tail += n;
        // FAT only enters the file size on close/sync: without sync, after an empty battery or switching off only
        // the header would be there and the rescue would find an empty file
        if (s_tail - s_synced >= SYNC_SAMPLES) {
            fflush(f);
            fsync(fileno(f));
            s_synced = s_tail;
        }
    }
}

static void writer_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
        xSemaphoreTake(s_wmx, portMAX_DELAY);
        drain(s_rec_f);
        xSemaphoreGive(s_wmx);
    }
}

bool rq_rec_begin(const rq_item_t *meta)
{
    if (s_count < 0 || s_rec_f) return false;   // no card at the start or already running
    if (!s_ring) s_ring = heap_caps_malloc(RING_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_ring) return false;
    if (!s_wmx) s_wmx = xSemaphoreCreateMutex();
    // internal stack: file system and SD driver
    if (s_wmx && !s_writer) xTaskCreatePinnedToCore(writer_task, "rq_writer", 4096, NULL, 4, &s_writer, 0);
    if (!s_writer) return false;   // no memory left: the recording is only in RAM
    if (storage_service_acquire(&s_rec_lease) != ESP_OK) return false;
    char p[96];
    path_of(p, sizeof(p), meta->id, "part");
    FILE *f = ensure_dir() && write_meta(meta) ? fopen(p, "w") : NULL;
    uint8_t h[44];
    wav_header(h, 0);
    if (!f || fwrite(h, 1, 44, f) != 44) {
        if (f) fclose(f);
        remove_files(meta->id);
        storage_service_release(&s_rec_lease);
        ESP_LOGW(TAG, "cannot create the recording file");
        return false;
    }
    fflush(f);
    fsync(fileno(f));   // file and header are safely on the card
    strlcpy(s_rec_id, meta->id, sizeof(s_rec_id));
    s_head = s_tail = s_synced = 0;
    s_rec_err = false;
    s_rec_f = f;
    return true;
}

bool rq_rec_push(const int16_t *samples, size_t n)
{
    if (!s_rec_f || s_rec_err) return false;
    if (s_head - s_tail + n > RING_SAMPLES) {   // the card hangs for more than 16 s
        ESP_LOGE(TAG, "the card cannot keep up");
        s_rec_err = true;
        return false;
    }
    size_t at = s_head % RING_SAMPLES;
    size_t first = n < RING_SAMPLES - at ? n : RING_SAMPLES - at;
    memcpy(s_ring + at, samples, first * sizeof(int16_t));
    memcpy(s_ring, samples + first, (n - first) * sizeof(int16_t));
    s_head += n;
    if (s_head - s_tail >= WRITE_SAMPLES) xTaskNotifyGive(s_writer);
    return true;
}

bool rq_save(const rq_item_t *meta, const int16_t *samples, size_t n)
{
    if (!rq_rec_begin(meta)) return false;
    size_t done = 0;
    while (done < n && !s_rec_err) {
        if (s_head - s_tail > RING_SAMPLES / 2) {   // let the writer catch up
            xTaskNotifyGive(s_writer);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        size_t k = n - done < WRITE_SAMPLES ? n - done : WRITE_SAMPLES;
        if (!rq_rec_push(samples + done, k)) break;
        done += k;
    }
    return rq_rec_end(done == n);
}

bool rq_rec_end(bool keep)
{
    if (!s_rec_f) return false;
    // the rest to the card (wait at most 5 s)
    for (int i = 0; i < 100 && s_tail < s_head && !s_rec_err; i++) {
        xTaskNotifyGive(s_writer);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    xSemaphoreTake(s_wmx, portMAX_DELAY);
    FILE *f = s_rec_f;
    s_rec_f = NULL;   // the writer does not touch the file any more
    drain(f);         // if something is left
    xSemaphoreGive(s_wmx);
    bool ok = keep && !s_rec_err && s_tail == s_head && fix_header(f, (uint32_t)s_tail);
    if (fclose(f) != 0) ok = false;
    char p[96], q[96];
    path_of(p, sizeof(p), s_rec_id, "part");
    path_of(q, sizeof(q), s_rec_id, "wav");
    if (ok && rename(p, q) == 0) {
        s_count++;
    } else {
        if (keep) ESP_LOGW(TAG, "recording %s not saved on the card", s_rec_id);
        remove_files(s_rec_id);
        ok = false;
    }
    storage_service_release(&s_rec_lease);
    return ok;
}

bool rq_rec_rescue(size_t have)
{
    if (!s_rec_f) return false;
    xSemaphoreTake(s_wmx, portMAX_DELAY);
    FILE *f = s_rec_f;
    s_rec_f = NULL;
    xSemaphoreGive(s_wmx);
    fclose(f);   // may fail, the card has just done so
    char q[96];
    struct stat st;
    path_of(q, sizeof(q), s_rec_id, "wav");
    if (s_tail > have) salvage(s_rec_id);
    const bool ok = s_tail > have && stat(q, &st) == 0;
    if (ok) s_count++;
    else remove_files(s_rec_id);   // RAM has all of it
    storage_service_release(&s_rec_lease);
    return ok;
}

// open the file (lease is there already); false = unreadable, then it is out of the queue
static bool open_item(rq_item_t *it)
{
    char p[96];
    struct stat st;
    path_of(p, sizeof(p), it->id, "wav");
    const bool there = stat(p, &st) == 0;
    it->samples = there && st.st_size > 44 ? (uint32_t)((st.st_size - 44) / 2) : 0;
    s_read_f = it->samples ? fopen(p, "r") : NULL;
    if (s_read_f && fseek(s_read_f, 44, SEEK_SET) != 0) {
        fclose(s_read_f);
        s_read_f = NULL;
    }
    if (!s_read_f) {   // out of the way, otherwise the queue gets stuck on it. Only an empty one is deleted
        const bool aside = (it->samples || !there) && put_aside(it->id);
        if (!aside) remove_files(it->id);
        ESP_LOGW(TAG, "recording %s not readable, %s", it->id, aside ? "put aside" : there ? "deleted" : "not there");
        if ((there || aside) && s_count > 0) s_count--;
        return false;
    }
    return true;
}

bool rq_open(const char *id, rq_item_t *out)
{
    if (s_count <= 0 || s_read_f) return false;
    if (storage_service_acquire(&s_read_lease) != ESP_OK) return false;
    memset(out, 0, sizeof(*out));
    strlcpy(out->id, id, sizeof(out->id));
    read_meta(out);
    if (!open_item(out)) {
        storage_service_release(&s_read_lease);
        return false;
    }
    return true;
}

bool rq_open_oldest(rq_item_t *out)
{
    if (s_count <= 0 || s_read_f) return false;
    if (storage_service_acquire(&s_read_lease) != ESP_OK) return false;
    DIR *d = opendir(RQ_DIR);
    bool found = false;
    int n = 0;
    if (d) {
        struct dirent *e;
        rq_item_t cand;
        while ((e = readdir(d))) {
            if (!is_wav(e->d_name)) continue;
            memset(&cand, 0, sizeof(cand));
            strlcpy(cand.id, e->d_name, 37);
            read_meta(&cand);
            if (cand.server != s_server) continue;
            n++;
            if (!found || cand.recorded_at < out->recorded_at) {   // oldest first
                *out = cand;
                found = true;
            }
        }
        closedir(d);
    }
    s_count = n;   // compare with the card
    if (found && !open_item(out)) found = false;
    if (!found) storage_service_release(&s_read_lease);
    return found;
}

size_t rq_read(void *buf, size_t len)
{
    return s_read_f ? fread(buf, 1, len, s_read_f) : 0;
}

void rq_close(void)
{
    if (!s_read_f) return;
    fclose(s_read_f);
    s_read_f = NULL;
    storage_service_release(&s_read_lease);
}

void rq_remove(const char *id)
{
    storage_service_lease_t lease = {0};
    if (storage_service_acquire(&lease) != ESP_OK) return;
    remove_files(id);
    char p[96];
    struct stat st;
    path_of(p, sizeof(p), id, "wav");
    if (stat(p, &st) == 0) {
        ESP_LOGE(TAG, "recording %s cannot be deleted, is the card worn out?", id);
        s_stuck[s_stuck_n++ % 64] = id_end(id);
    }
    storage_service_release(&lease);
    if (s_count > 0) s_count--;
}

bool rq_reject(const char *id)
{
    storage_service_lease_t lease = {0};
    if (storage_service_acquire(&lease) != ESP_OK) return false;
    ESP_LOGE(TAG, "recording %s refused by the server, put aside", id);
    const bool ok = put_aside(id);
    if (ok && s_count > 0) s_count--;
    storage_service_release(&lease);
    return ok;
}
