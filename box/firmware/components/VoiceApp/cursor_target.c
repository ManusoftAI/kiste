#include "cursor_target.h"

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
static char s_name[24];
static int s_server = -1;         // the name is from this one

static int ask(char *name, size_t size)   // HTTP code, 0 = nobody answers
{
    char url[200], auth[160], body[128];
    snprintf(url, sizeof(url), "%s/api/box/cursor?device=%s", box_server_url(), box_device());
    snprintf(auth, sizeof(auth), "Bearer %s", box_token());
    name[0] = 0;
    esp_http_client_config_t cfg = {.url = url, .timeout_ms = 4000, .buffer_size = 512, .buffer_size_tx = 512};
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
    if (s) strlcpy(name, s, size);
    cJSON_Delete(j);
    return status;
}

static void task(void *arg)
{
    for (;;) {
        taskENTER_CRITICAL(&s_lock);
        const bool shown = esp_timer_get_time() - s_shown_at < SHOWN_US;
        taskEXIT_CRITICAL(&s_lock);
        if (!shown) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        uint32_t wait = EVERY_MS;
        // While somebody talks or waits the network belongs to that, and the name stays as it was
        if (box_power_screen() != BOX_SCREEN_ON || ve_in_use()) {
            wait = 500;
        } else if (!ve_online()) {
            wait = 500;
            taskENTER_CRITICAL(&s_lock);
            s_name[0] = 0;
            taskEXIT_CRITICAL(&s_lock);
        } else {
            char name[sizeof(s_name)];
            const int server = cfg_server_id();
            if (ask(name, sizeof(name)) == 404) wait = OLD_SERVER_MS;
            taskENTER_CRITICAL(&s_lock);
            strlcpy(s_name, name, sizeof(s_name));
            s_server = server;
            taskEXIT_CRITICAL(&s_lock);
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait));
    }
}

bool ct_name(char *out, size_t n)
{
    const int server = cfg_server_id();
    const int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&s_lock);
    const bool again = now - s_shown_at >= SHOWN_US || !s_shown_at, other = s_server != server;
    s_shown_at = now;
    if (again || other) s_name[0] = 0;   // from last time, or from another server: not true any more
    const bool wake = again || (other && s_server >= 0);
    if (other) s_server = -1;
    strlcpy(out, s_name, n);
    taskEXIT_CRITICAL(&s_lock);
    // Only HTTP, no flash access: the stack can live in PSRAM, internal memory is scarce
    if (!s_task && !s_failed) s_failed = xTaskCreatePinnedToCoreWithCaps(task, "cursor", 6144, NULL, 2, &s_task, 1, MALLOC_CAP_SPIRAM) != pdPASS;
    else if (wake && s_task) xTaskNotifyGive(s_task);
    return out[0] != 0;
}
