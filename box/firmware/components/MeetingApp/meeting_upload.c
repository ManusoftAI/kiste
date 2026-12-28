#include "meeting_upload.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "box_battery.h"
#include "box_config.h"
#include "box_tune.h"
#include "box_power.h"
#include "box_service.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "meeting_file.h"
#include "storage_service.h"
#include "voice_engine.h"

static const char *TAG = "meeting";

#define CHUNK 8192
#define LOOK_MS (10 * 1000)
#define LIST_MS (5 * 1000)                   // while the list is open
#define ASK_MS (60 * 1000)                   // is it written down? Then it can be deleted from the card
#define WATCH_MS (5 * 1000)                  // the same while the box stays awake for it, see watching()
#define ALARM_MIN_PCT 15                     // battery
#define LIST_BYTES (24 * 1024)
#define RETRY_MS (30 * 1000)                 // the server did not answer
#define REFUSED_MS (60 * 60 * 1000)          // it does not want it (too old for meetings): trying more often is no use

static TaskHandle_t s_task;
static volatile meet_upload_t s_state = MEET_WAITING;   // not looked yet
static volatile bool s_new, s_list_open, s_ask;

// Only the task writes the list; the display takes a copy
static SemaphoreHandle_t s_lock;
static struct { mf_card_t card[ML_MAX]; ml_item_t server[ML_MAX], list[ML_MAX]; } *s_l;   // in PSRAM
static int s_servers, s_items;
static unsigned s_version;
static bool s_online;

// Over deep sleep: what the server is still writing down, and what is finished and nobody has seen yet
static RTC_DATA_ATTR struct {
    bool waiting;
    int seconds;     // of the longest one
    int tries;       // how often the box woke up for it in vain
    bool news;
    ml_item_t item;
} s_rtc;

static int minute_of_day(void)
{
    const time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    return tm.tm_year + 1900 < 2025 ? -1 : tm.tm_hour * 60 + tm.tm_min;
}

static ml_times_t times(void)
{
    return (ml_times_t){cfg_tune(TUNE_meeting_look_after), cfg_tune(TUNE_quiet_from), cfg_tune(TUNE_quiet_until)};
}

static bool may_wait(void)   // is there something to wait for, and battery for it?
{
    int pct = -1, mv;
    bool charging = false;
    if (!s_rtc.waiting || ve_get_muted()) return false;
    return !box_battery_get(&pct, &mv, &charging) || charging || pct < 0 || pct >= ALARM_MIN_PCT;
}

// Just sent: a short meeting is written down in less than a minute. Asleep, the box would only look after three. In the dark
// it is awake a bit longer instead. At night there is no gong to wait for.
static int64_t s_watch_until;   // ms, 0 = no

static bool watching(void)
{
    const ml_times_t t = times();
    if (s_watch_until && (esp_timer_get_time() / 1000 >= s_watch_until || !may_wait() || !ml_watch(s_rtc.seconds) ||
                          ml_night(&t, minute_of_day()))) s_watch_until = 0;
    return s_watch_until != 0;
}

int meeting_alarm(void)
{
    if (!may_wait()) return 0;
    const ml_times_t t = times();
    return ml_alarm(&t, s_rtc.tries, s_rtc.seconds, minute_of_day());
}

bool meeting_news(ml_item_t *out, bool take)
{
    if (!s_rtc.news || !s_lock || xSemaphoreTake(s_lock, 0) != pdTRUE) return false;
    if (out) *out = s_rtc.item;
    if (take) s_rtc.news = false;
    xSemaphoreGive(s_lock);
    return true;
}

static void finished(const ml_item_t *m)
{
    if (s_list_open && box_power_screen() != BOX_SCREEN_OFF) return;   // somebody is looking at it
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_rtc.item = *m;
    s_rtc.news = true;
    xSemaphoreGive(s_lock);
    const ml_times_t t = times();
    const bool night = ml_night(&t, minute_of_day());
    ESP_LOGI(TAG, "%s is ready%s", m->id, night ? ", no gong at night" : ve_get_muted() ? ", no gong while muted" : ": gong");
    if (!night) ve_gong();
}

meet_upload_t meeting_upload_state(void) { return s_state; }

void meeting_upload_look(void)
{
    s_new = true;
    s_state = MEET_WAITING;
    if (s_task) xTaskNotifyGive(s_task);
}

void meeting_list_open(bool open)
{
    s_list_open = open;
    if (open && s_task) xTaskNotifyGive(s_task);
}

void meeting_list_ask(void)
{
    s_ask = true;
    if (s_task) xTaskNotifyGive(s_task);
}

unsigned meeting_list_get(unsigned have, ml_item_t *out, int *n, bool *online)
{
    if (!s_lock || xSemaphoreTake(s_lock, 0) != pdTRUE) return have;   // the display does not wait, there is a next time
    const unsigned v = s_version;
    if (v != have) {
        memcpy(out, s_l->list, sizeof(*out) * (size_t)s_items);
        *n = s_items;
        *online = s_online;
    }
    xSemaphoreGive(s_lock);
    return v;
}

// A question goes first, a piece that broke off is sent again afterwards
static bool must_wait(void) { return ve_in_use() || ve_aside() || box_ota_busy() || !ve_online(); }

static int send_file(const mf_file_t *f)   // HTTP code, 0 = did not get through
{
    struct stat st;
    FILE *in = stat(f->path, &st) == 0 ? fopen(f->path, "rb") : NULL;
    char *buf = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM);
    char url[200], auth[160];
    snprintf(url, sizeof(url), "%s/api/box/meetings/%s/%s?device=%s", box_server_url(), f->id, f->name, box_device());
    snprintf(auth, sizeof(auth), "Bearer %s", box_token());
    esp_http_client_config_t cfg = {.url = url, .method = HTTP_METHOD_POST, .timeout_ms = 10000, .buffer_size = 1024,
                                    .buffer_size_tx = 1024};
    esp_http_client_handle_t c = in && buf ? esp_http_client_init(&cfg) : NULL;
    int status = 0;
    if (c) {
        const int64_t t0 = esp_timer_get_time();
        esp_http_client_set_header(c, "Authorization", auth);
        esp_http_client_set_header(c, "Content-Type", "application/octet-stream");
        esp_wifi_set_ps(WIFI_PS_NONE);   // with power saving it is many times slower; off anyway while awake
        long left = (long)st.st_size;
        bool ok = esp_http_client_open(c, (int)left) == ESP_OK;
        while (ok && left > 0) {
            const size_t n = left < CHUNK ? (size_t)left : CHUNK;
            ok = !must_wait() && fread(buf, 1, n, in) == n;
            for (size_t at = 0; ok && at < n;) {
                const int w = esp_http_client_write(c, buf + at, (int)(n - at));
                if (w <= 0) ok = false; else at += (size_t)w;
            }
            left -= (long)n;
        }
        if (ok && esp_http_client_fetch_headers(c) >= 0) status = esp_http_client_get_status_code(c);
        esp_http_client_cleanup(c);
        ESP_LOGI(TAG, "%s/%s: %ld KB in %d ms (HTTP %d)", f->id, f->name, (long)st.st_size / 1024,
                 (int)((esp_timer_get_time() - t0) / 1000), status);
    }
    free(buf);
    if (in) fclose(in);
    return status;
}

static bool fetch(const char *url, char *buf, int cap)
{
    char auth[160];
    snprintf(auth, sizeof(auth), "Bearer %s", box_token());
    esp_http_client_config_t cfg = {.url = url, .timeout_ms = 5000, .buffer_size = 1024, .buffer_size_tx = 1024};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    esp_http_client_set_header(c, "Authorization", auth);
    int n = 0;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        esp_http_client_get_status_code(c) == 200) {
        n = esp_http_client_read_response(c, buf, cap - 1);
        if (!esp_http_client_is_complete_data_received(c)) n = 0;   // half a list says nothing
    }
    esp_http_client_cleanup(c);
    buf[n > 0 ? n : 0] = 0;
    return n > 0;
}

// Reads the card (card: it is ours, not lent to a computer) and asks the server (ask), deletes from the card what the server has in writing.
// Returns whether the server is still at something that was sent.
static bool update_list(int server, bool card, bool ask, const char *sending)
{
    int cards = card ? mf_list(server, s_l->card, ML_MAX) : 0;
    bool online = false;
    char *buf = ask ? heap_caps_malloc(LIST_BYTES, MALLOC_CAP_SPIRAM) : NULL;
    if (buf) {
        char url[200];
        snprintf(url, sizeof(url), "%s/api/box/meetings?device=%s", box_server_url(), box_device());
        const int n = fetch(url, buf, LIST_BYTES) ? ml_parse(buf, s_l->server, ML_MAX) : -1;
        online = n >= 0 && server == cfg_server_id();
        if (online) s_servers = n;
    }
    free(buf);
    bool waiting = false;
    int longest = 0;
    const ml_item_t *ready = NULL;
    for (int i = 0; i < cards; i++) {
        bool gone = false, failed = false;
        for (int k = 0; online && s_l->card[i].sent && k < s_servers; k++) {
            if (strcmp(s_l->server[k].id, s_l->card[i].id) != 0) continue;
            failed = s_l->server[k].state == ML_FAILED;
            if (!s_l->server[k].done) continue;
            gone = mf_delete(s_l->card[i].id);
            const ml_state_t st = s_l->server[k].state;
            if (gone && (st == ML_NAMES || st == ML_READY) && (!ready || s_l->server[k].t > ready->t)) ready = &s_l->server[k];
            ESP_LOGI(TAG, "%s is written down, %s", s_l->card[i].id, gone ? "deleted from the card" : "cannot be deleted");
        }
        if (gone) s_l->card[i--] = s_l->card[--cards];
        else if (s_l->card[i].sent && !failed) {
            waiting = true;
            if (s_l->card[i].seconds > longest) longest = s_l->card[i].seconds;
        }
    }
    if (online && card) {   // otherwise nobody knows
        s_rtc.waiting = waiting;
        s_rtc.seconds = longest;
        if (ready) finished(ready);
        if (!waiting) s_rtc.tries = 0;
    }
    static ml_item_t *next;
    if (!next) next = heap_caps_malloc(sizeof(*next) * ML_MAX, MALLOC_CAP_SPIRAM);
    if (!next) return waiting;
    memset(next, 0, sizeof(*next) * ML_MAX);
    const int n = ml_merge(s_l->card, cards, s_l->server, s_servers, sending, next, ML_MAX);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (sending[0]) online = s_online;   // only the card was read
    if (!s_version || n != s_items || online != s_online || memcmp(next, s_l->list, sizeof(*next) * (size_t)n)) {
        memcpy(s_l->list, next, sizeof(*next) * (size_t)n);
        s_items = n;
        s_online = online;
        s_version++;
    }
    xSemaphoreGive(s_lock);
    return waiting;
}

static bool send_all(int server, int64_t *again)   // true = the last piece has just gone out
{
    static mf_file_t f;
    int status = 200;
    bool sent = false, complete = false;
    while (status == 200 && !must_wait() && server == cfg_server_id()) {
        s_new = false;
        if (!mf_todo(server, &f)) {
            if (!s_new) s_state = MEET_ALL_SENT;   // otherwise one has ended while looking
            if (sent) {   // update_list looks closer, but it may not get there any more
                s_rtc.waiting = complete = true;
                s_rtc.tries = 0;
            }
            break;
        }
        s_state = MEET_SENDING;
        if (s_list_open) update_list(server, true, false, f.id);
        ve_keep_awake(true);   // only while it gets on: a server that is away must not empty the battery
        status = send_file(&f);
        if (status == 200 && !mf_sent(&f)) {   // otherwise the same one would go out over and over
            ESP_LOGE(TAG, "the card does not take the note that %s has arrived", f.name);
            status = 400;
        }
        sent = status == 200;
    }
    ve_keep_awake(false);
    if (s_state == MEET_SENDING) s_state = MEET_WAITING;
    if (status != 200) *again = esp_timer_get_time() / 1000 + (status >= 400 && status < 500 ? REFUSED_MS : RETRY_MS);
    return complete;
}

static void upload_task(void *arg)
{
    int server = 0;
    int64_t send_at = 0, ask_at = 0;   // ms
    for (;;) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_list_open ? LIST_MS : watching() ? WATCH_MS : LOOK_MS)) && s_new) send_at = 0;
        if (!watching()) ve_keep_awake(false);   // here, because without a server it goes no further below
        const int64_t now = esp_timer_get_time() / 1000;
        if (server != cfg_server_id()) {   // maybe there is something for this one
            s_state = MEET_WAITING;
            send_at = ask_at = 0;
            s_servers = 0;
        }
        server = cfg_server_id();
        const bool open = s_list_open && box_power_screen() == BOX_SCREEN_ON;   // in the dark it would only cost battery
        const bool can = !must_wait(), send = can && s_state != MEET_ALL_SENT && now >= send_at;
        const bool ask = can && (open || s_ask || now >= ask_at);
        if (ask) s_ask = false;
        storage_service_lease_t lease = {0};
        if (!send && !ask && !open) continue;
        const bool card = storage_service_acquire(&lease) == ESP_OK;
        const bool complete = send && card && send_all(server, &send_at);
        if (complete) {
            s_rtc.seconds = 0;   // not known before the next look at the card
            s_watch_until = esp_timer_get_time() / 1000 + ML_WATCH_S * 1000;
        }
        if (ask || open) {   // without a card the server still has its list
            const bool waiting = update_list(server, card, ask && !must_wait(), "");
            ask_at = waiting ? now + (watching() ? WATCH_MS : ASK_MS) : INT64_MAX;   // the next one that is sent asks again
            if (ask && s_online && s_state != MEET_WAITING) box_power_alone_done();
        }
        if (send && card) ask_at = now + (complete ? WATCH_MS : ASK_MS);
        if (card) storage_service_release(&lease);
        ve_keep_awake(watching());
    }
}

bool meeting_upload_start(void)
{
    if (s_task) return true;
    if (box_power_alone()) ESP_LOGI(TAG, "woken by the alarm to look for a meeting, time %d", ++s_rtc.tries);
    s_lock = xSemaphoreCreateMutex();
    s_l = heap_caps_calloc(1, sizeof(*s_l), MALLOC_CAP_SPIRAM);
    // HTTP and the card, no flash access: the stack can live in PSRAM, internal memory is scarce
    return s_lock && s_l && xTaskCreatePinnedToCoreWithCaps(upload_task, "meet_up", 8192, NULL, 2, &s_task, 1,
                                                            MALLOC_CAP_SPIRAM) == pdPASS;
}
