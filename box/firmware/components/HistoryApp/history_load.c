#include "history_load.h"

#include <stdio.h>
#include <string.h>
#include "box_config.h"
#include "box_power.h"
#include "box_service.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "voice_engine.h"

static const char *TAG = "history";

#define BYTES (96 * 1024)
#define AGAIN_MS 6000        // what a conversation was about may still be written, and another device may have added something

typedef enum { DO_NOTHING, DO_GO_ON, DO_DELETE, DO_INSERT } wish_t;
typedef struct { hl_kind_t kind; char id[64]; bool on; wish_t wish; unsigned turn; } want_t;

static TaskHandle_t s_task;
static SemaphoreHandle_t s_lock;
static want_t s_want;                        // under s_lock, like everything below
static int s_done;
static struct {
    hl_info_t list_info, page_info;
    unsigned list_v, page_v;
    hp_item_t list[HP_ITEMS], next[HP_ITEMS];
    hp_turn_t turns[HP_TURNS], next_turns[HP_TURNS];
    char text[HL_WHOLE], next_text[HL_WHOLE], json[BYTES];
} *s;                                        // PSRAM. next*, json: only the task

static int call_for(int ms, int method, const char *path)   // HTTP code, 0 = nobody answers. The answer is in s->json
{
    char url[256], auth[160];
    snprintf(url, sizeof(url), "%s%s", box_server_url(), path);
    snprintf(auth, sizeof(auth), "Bearer %s", box_token());
    esp_http_client_config_t cfg = {.url = url, .method = method, .timeout_ms = ms, .buffer_size = 1024, .buffer_size_tx = 1024};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return 0;
    esp_http_client_set_header(c, "Authorization", auth);
    int status = 0, n = 0;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) {
        status = esp_http_client_get_status_code(c);
        n = esp_http_client_read_response(c, s->json, BYTES - 1);
        if (status == 200 && !esp_http_client_is_complete_data_received(c)) status = 0;   // half a list says nothing
    }
    esp_http_client_cleanup(c);
    s->json[n > 0 ? n : 0] = 0;
    return status;
}

static int call(int method, const char *path) { return call_for(5000, method, path); }

static hl_state_t state_of(int status, int n, bool page)
{
    if (status == 200) return n < 0 ? HL_OLD : HL_READY;
    if (status == 409) return HL_NO_KIDS;
    if (status == 404) return page ? HL_GONE : HL_OLD;
    if (status == 405) return HL_OLD;   // it can delete this one, but not show it
    return HL_OFFLINE;
}

static bool still(const want_t *w)   // under s_lock
{
    return s_want.on && s_want.turn == w->turn;
}

static void load_list(const want_t *w)
{
    char path[96];
    if (w->kind == HL_TEXTS) snprintf(path, sizeof(path), "/api/dictations?limit=%d&chars=200", HP_ITEMS);
    else snprintf(path, sizeof(path), "/api/%sconversations?limit=%d", w->kind == HL_KIDS ? "kids/" : "", HP_ITEMS);
    const int status = call(HTTP_METHOD_GET, path);
    hl_info_t info = {0};
    if (status == 200) info.n = w->kind == HL_TEXTS ? hp_texts(s->json, s->next, HP_ITEMS, &info.days) : hp_talks(s->json, s->next, HP_ITEMS);
    info.state = state_of(status, info.n, false);
    if (info.n < 0) info.n = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    // Not reachable for a moment: what was there stays
    const bool keep = info.state == HL_OFFLINE && s->list_info.state == HL_READY;
    if (still(w) && !keep && (memcmp(&info, &s->list_info, sizeof(info)) != 0 || memcmp(s->next, s->list, sizeof(s->list[0]) * (size_t)info.n) != 0)) {
        memcpy(s->list, s->next, sizeof(s->list[0]) * (size_t)info.n);
        s->list_info = info;
        s->list_v++;
    }
    xSemaphoreGive(s_lock);
}

static void load_page(const want_t *w)
{
    char path[160];
    if (w->kind == HL_TEXTS) snprintf(path, sizeof(path), "/api/dictations/%s", w->id);
    else snprintf(path, sizeof(path), "/api/%sconversations/%s?last=%d&chars=%d", w->kind == HL_KIDS ? "kids/" : "", w->id, HP_TURNS, HP_TEXT);
    const int status = call(HTTP_METHOD_GET, path);
    hl_info_t info = {0};
    if (status == 200) info.n = w->kind == HL_TEXTS ? (hp_text(s->json, s->next_text, HL_WHOLE) ? 1 : -1) : hp_turns(s->json, s->next_turns, HP_TURNS);
    info.state = state_of(status, info.n, true);
    if (info.n < 0) info.n = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    // Looked at once more: what is shown only changes if there is something else, and stays if nobody answers
    const bool same = memcmp(&info, &s->page_info, sizeof(info)) == 0 && (w->kind == HL_TEXTS ? strcmp(s->text, s->next_text) == 0
                      : memcmp(s->turns, s->next_turns, sizeof(s->turns[0]) * (size_t)info.n) == 0);
    if (still(w) && !same && !(info.state == HL_OFFLINE && s->page_info.state == HL_READY)) {
        memcpy(s->turns, s->next_turns, sizeof(s->turns));
        memcpy(s->text, s->next_text, sizeof(s->text));
        s->page_info = info;
        s->page_v++;
    }
    xSemaphoreGive(s_lock);
}

static void act(const want_t *w)
{
    char path[200];
    int status, done = 1;
    if (w->wish == DO_DELETE) {
        snprintf(path, sizeof(path), "/api/dictations/%s", w->id);
        status = call(HTTP_METHOD_DELETE, path);
        if (status == 404) status = 200;   // it is gone already
    } else if (w->wish == DO_INSERT) {
        snprintf(path, sizeof(path), "/api/dictations/%s/insert?device=%s", w->id, box_device());
        status = call_for(12000, HTTP_METHOD_POST, path);   // the computer has to fetch it and to write it
        if (status == 200) done = hp_inserted(s->json) ? 1 : HL_NOBODY;
    } else {
        snprintf(path, sizeof(path), "/api/%sconversations/%s/continue", w->kind == HL_KIDS ? "kids/" : "", w->id);
        status = call(HTTP_METHOD_POST, path);
    }
    ESP_LOGI(TAG, "%s: HTTP %d", w->wish == DO_DELETE ? "delete" : w->wish == DO_INSERT ? "insert" : "go on", status);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (still(w)) s_done = status == 200 ? done : -1;
    xSemaphoreGive(s_lock);
}

static void task(void *arg)
{
    unsigned last = 0;
    for (;;) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        const want_t w = s_want;
        s_want.wish = DO_NOTHING;
        xSemaphoreGive(s_lock);
        // In the dark nobody reads it. While somebody talks the network belongs to that
        const bool may = w.on && box_power_screen() != BOX_SCREEN_OFF && !ve_recording();
        if (may && w.wish) act(&w);
        else if (may && w.id[0] && w.turn != last) load_page(&w);
        else if (may && !w.id[0]) load_list(&w);
        if (may) last = w.turn;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        const bool more = s_want.on && (s_want.wish || s_want.turn != last);
        if (!may && w.wish && s_want.turn == w.turn) s_done = -1;
        xSemaphoreGive(s_lock);
        ulTaskNotifyTake(pdTRUE, !w.on ? portMAX_DELAY : pdMS_TO_TICKS(more ? 300 : AGAIN_MS));
    }
}

bool hl_start(void)
{
    if (s_task) return true;
    s_lock = xSemaphoreCreateMutex();
    s = heap_caps_calloc(1, sizeof(*s), MALLOC_CAP_SPIRAM);
    // Only HTTP, no flash access: the stack can live in PSRAM, internal memory is scarce
    return s_lock && s && xTaskCreatePinnedToCoreWithCaps(task, "history", 8192, NULL, 2, &s_task, 1, MALLOC_CAP_SPIRAM) == pdPASS;
}

static void want(bool on, const hl_kind_t *kind, const char *id, wish_t wish)
{
    if (!s_task) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_want.on = on;
    if (kind) {
        s_want.kind = *kind;
        s->list_info = (hl_info_t){0};
        s->list_v++;
    }
    if (id) {
        strlcpy(s_want.id, id, sizeof(s_want.id));
        s->page_info = (hl_info_t){0};
        s->page_v++;
    }
    s_want.wish = wish;
    s_want.turn++;
    s_done = 0;
    xSemaphoreGive(s_lock);
    xTaskNotifyGive(s_task);
}

void hl_list(hl_kind_t kind) { want(true, &kind, "", DO_NOTHING); }
void hl_open(const char *id) { want(true, NULL, id ? id : "", DO_NOTHING); }
void hl_look(void) { want(true, NULL, NULL, DO_NOTHING); }
void hl_stop(void) { want(false, NULL, NULL, DO_NOTHING); }
void hl_go_on(void) { want(true, NULL, NULL, DO_GO_ON); }
void hl_delete(void) { want(true, NULL, NULL, DO_DELETE); }
void hl_insert(void) { want(true, NULL, NULL, DO_INSERT); }

int hl_done(void)
{
    if (!s_task || xSemaphoreTake(s_lock, 0) != pdTRUE) return 0;
    const int done = s_done;
    s_done = 0;
    xSemaphoreGive(s_lock);
    return done;
}

unsigned hl_items(unsigned have, hl_info_t *info, hp_item_t *out)
{
    if (!s_task || xSemaphoreTake(s_lock, 0) != pdTRUE) return have;   // the display does not wait, there is a next time
    const unsigned v = s->list_v;
    if (v != have) {
        *info = s->list_info;
        memcpy(out, s->list, sizeof(s->list));
    }
    xSemaphoreGive(s_lock);
    return v;
}

unsigned hl_page(unsigned have, hl_info_t *info, hp_turn_t *turns, char *text)
{
    if (!s_task || xSemaphoreTake(s_lock, 0) != pdTRUE) return have;
    const unsigned v = s->page_v;
    if (v != have) {
        *info = s->page_info;
        memcpy(turns, s->turns, sizeof(s->turns));
        memcpy(text, s->text, sizeof(s->text));
    }
    xSemaphoreGive(s_lock);
    return v;
}
