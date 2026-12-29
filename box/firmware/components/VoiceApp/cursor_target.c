#include "cursor_target.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "box_config.h"
#include "box_power.h"
#include "box_service.h"
#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "voice_engine.h"

#define EVERY_MS 5000             // a computer that was locked meanwhile must not stand there for long
#define OLD_SERVER_MS 60000
#define SHOWN_US 3000000LL        // nobody has asked for the name for so long: it is not on the display any more

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_task;
static bool s_failed;
static int64_t s_shown_at;        // under s_lock, like the next two
#define NAMES 6
typedef struct {
    ct_target_t t;
    char names[NAMES][sizeof(((ct_target_t *)0)->name)];
    int n;
} seen_t;
static seen_t s_seen;
static int s_server = -1;         // the names are from this one
static bool s_wished;             // chosen here, and the server does not know it yet
static uint32_t s_wish;           // counts them: another tap while the server is being told

// to: NULL = only ask, "" = the one used last. HTTP code, 0 = nobody answers
static int ask(const char *to, seen_t *out)
{
    char url[240], auth[160], body[384], name[sizeof(out->t.name)] = "";
    size_t len = 0;
    for (const char *c = to ? to : ""; *c && len < sizeof(name) - 1; c++) {   // the server gives only names that need no encoding, but it is not ours to trust
        if (isalnum((unsigned char)*c) || *c == '-' || *c == '_') name[len++] = *c;
    }
    snprintf(url, sizeof(url), "%s/api/box/cursor?device=%s%s%s", box_server_url(), box_device(), to ? "&to=" : "", name);
    snprintf(auth, sizeof(auth), "Bearer %s", box_token());
    *out = (seen_t){0};
    esp_http_client_config_t cfg = {.method = to ? HTTP_METHOD_POST : HTTP_METHOD_GET, .url = url, .timeout_ms = 4000, .buffer_size = 512, .buffer_size_tx = 512};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return 0;
    esp_http_client_set_header(c, "Authorization", auth);
    int status = 0, n = 0;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) {
        status = esp_http_client_get_status_code(c);
        n = esp_http_client_read_response(c, body, sizeof(body) - 1);
    }
    esp_http_client_cleanup(c);
    body[n > 0 ? n : 0] = 0;
    if (status != 200) return status;
    cJSON *j = cJSON_Parse(body);
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "name"));
    if (s) strlcpy(out->t.name, s, sizeof(out->t.name));
    out->t.chosen = cJSON_IsTrue(cJSON_GetObjectItem(j, "chosen"));
    out->t.there = out->t.name[0] && !cJSON_IsFalse(cJSON_GetObjectItem(j, "there"));   // an older server names only those
    const cJSON *one;
    cJSON_ArrayForEach(one, cJSON_GetObjectItem(j, "names")) {
        if (out->n < NAMES && cJSON_IsString(one)) strlcpy(out->names[out->n++], one->valuestring, sizeof(out->names[0]));
    }
    out->t.several = out->n > 1 || out->t.chosen;
    cJSON_Delete(j);
    return status;
}

static void task(void *arg)
{
    for (;;) {
        taskENTER_CRITICAL(&s_lock);
        const bool shown = esp_timer_get_time() - s_shown_at < SHOWN_US, wished = s_wished;
        const uint32_t wish = s_wish;
        char to[sizeof(s_seen.t.name)] = "";
        if (s_seen.t.chosen) strcpy(to, s_seen.t.name);
        taskEXIT_CRITICAL(&s_lock);
        if (!shown && !wished) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        uint32_t wait = EVERY_MS;
        // While somebody talks or waits the network belongs to that, and the name stays as it was. Only a choice cannot wait:
        // the server has to know it before the text arrives
        if (!wished && (box_power_screen() != BOX_SCREEN_ON || ve_in_use())) {
            wait = 500;
        } else if (!ve_online()) {
            wait = 500;
            taskENTER_CRITICAL(&s_lock);
            s_seen = (seen_t){0};
            s_wished = false;   // it is not shown any more either
            taskEXIT_CRITICAL(&s_lock);
        } else {
            seen_t seen;
            const int server = cfg_server_id(), status = ask(wished ? to : NULL, &seen);
            if (status == 404) wait = OLD_SERVER_MS;
            else if (status != 200) wait = 1000;
            taskENTER_CRITICAL(&s_lock);
            if (s_wish == wish) {   // otherwise it was tapped meanwhile, and this is old
                s_seen = seen;      // not told: nothing is shown, and then what the server says
                s_server = server;
                s_wished = false;
            } else {
                wait = 0;
            }
            taskEXIT_CRITICAL(&s_lock);
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait));
    }
}

void ct_target(ct_target_t *out)
{
    const int server = cfg_server_id();
    const int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&s_lock);
    const bool again = now - s_shown_at >= SHOWN_US || !s_shown_at, other = s_server != server;
    s_shown_at = now;
    if (again || other) {
        s_seen = (seen_t){0};   // from last time, or from another server: not true any more
        if (again || s_server >= 0) {   // not at every call until the first answer is here: it would never count
            s_wished = false;
            s_wish++;
        }
    }
    const bool wake = again || (other && s_server >= 0);
    if (other) s_server = -1;
    *out = s_seen.t;
    taskEXIT_CRITICAL(&s_lock);
    // Only HTTP, no flash access: the stack can live in PSRAM, internal memory is scarce
    if (!s_task && !s_failed) s_failed = xTaskCreatePinnedToCoreWithCaps(task, "cursor", 7168, NULL, 2, &s_task, 1, MALLOC_CAP_SPIRAM) != pdPASS;
    else if (wake && s_task) xTaskNotifyGive(s_task);
}

bool ct_name(char *out, size_t n)
{
    ct_target_t t;
    ct_target(&t);
    strlcpy(out, t.there ? t.name : "", n);
    return out[0] != 0;
}

void ct_next(void)
{
    taskENTER_CRITICAL(&s_lock);
    int i = 0;   // from the one used last to the first
    if (s_seen.t.chosen) {
        while (i < s_seen.n && strcmp(s_seen.names[i], s_seen.t.name) != 0) i++;
        i++;     // a chosen one that is not there: behind the last, so back to the one used last
    }
    const bool some = s_seen.t.several;
    if (some) {
        s_seen.t.chosen = s_seen.t.there = i < s_seen.n;
        strcpy(s_seen.t.name, i < s_seen.n ? s_seen.names[i] : "");   // which one was used last, the server knows
        s_wished = true;
        s_wish++;
    }
    taskEXIT_CRITICAL(&s_lock);
    if (some && s_task) xTaskNotifyGive(s_task);
}
