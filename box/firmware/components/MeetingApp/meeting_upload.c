#include "meeting_upload.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "box_config.h"
#include "box_service.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "meeting_file.h"
#include "storage_service.h"
#include "voice_engine.h"

static const char *TAG = "meeting";

#define CHUNK 8192
#define LOOK_MS (10 * 1000)
#define RETRY_MS (30 * 1000)                 // the server did not answer
#define REFUSED_MS (60 * 60 * 1000)          // it does not want it (too old for meetings): trying more often is no use

static TaskHandle_t s_task;
static volatile meet_upload_t s_state = MEET_WAITING;   // not looked yet
static volatile bool s_new;

meet_upload_t meeting_upload_state(void) { return s_state; }

void meeting_upload_look(void)
{
    s_new = true;
    s_state = MEET_WAITING;
    if (s_task) xTaskNotifyGive(s_task);
}

// A question goes first, a piece that broke off is sent again afterwards
static bool must_wait(void) { return ve_in_use() || ve_aside() || box_ota_busy() || !ve_online(); }

static int send_file(const mf_file_t *f)   // HTTP code, 0 = did not get through
{
    struct stat st;
    FILE *in = stat(f->path, &st) == 0 ? fopen(f->path, "rb") : NULL;
    char *buf = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM);
    char url[200], auth[160];
    snprintf(url, sizeof(url), "%s/api/box/meetings/%s/%s", box_server_url(), f->id, f->name);
    snprintf(auth, sizeof(auth), "Bearer %s", box_token());
    esp_http_client_config_t cfg = {.url = url, .method = HTTP_METHOD_POST, .timeout_ms = 10000, .buffer_size = 1024,
                                    .buffer_size_tx = 1024};
    esp_http_client_handle_t c = in && buf ? esp_http_client_init(&cfg) : NULL;
    int status = 0;
    if (c) {
        const int64_t t0 = esp_timer_get_time();
        esp_http_client_set_header(c, "Authorization", auth);
        esp_http_client_set_header(c, "Content-Type", "application/octet-stream");
        esp_wifi_set_ps(WIFI_PS_NONE);   // with power saving it is many times slower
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
        if (!ve_in_use() && !box_ota_busy()) esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
        ESP_LOGI(TAG, "%s/%s: %ld KB in %d ms (HTTP %d)", f->id, f->name, (long)st.st_size / 1024,
                 (int)((esp_timer_get_time() - t0) / 1000), status);
    }
    free(buf);
    if (in) fclose(in);
    return status;
}

static void upload_task(void *arg)
{
    int server = 0, wait = LOOK_MS;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait));
        wait = LOOK_MS;
        if (server != cfg_server_id()) s_state = MEET_WAITING;   // maybe there is something for this one
        server = cfg_server_id();
        storage_service_lease_t lease = {0};
        if (s_state == MEET_ALL_SENT || must_wait() || storage_service_acquire(&lease) != ESP_OK) continue;
        static mf_file_t f;
        int status = 200;
        while (status == 200 && !must_wait() && server == cfg_server_id()) {
            s_new = false;
            if (!mf_todo(server, &f)) {
                if (!s_new) s_state = MEET_ALL_SENT;   // otherwise one has ended while looking
                break;
            }
            s_state = MEET_SENDING;
            ve_keep_awake(true);   // only while it gets on: a server that is away must not empty the battery
            status = send_file(&f);
            if (status == 200 && !mf_sent(&f)) {   // otherwise the same one would go out over and over
                ESP_LOGE(TAG, "the card does not take the note that %s has arrived", f.name);
                status = 400;
            }
        }
        ve_keep_awake(false);
        storage_service_release(&lease);
        if (s_state == MEET_SENDING) s_state = MEET_WAITING;
        if (status != 200) wait = status >= 400 && status < 500 ? REFUSED_MS : RETRY_MS;
    }
}

bool meeting_upload_start(void)
{
    // HTTP and reading from the card, no flash access: the stack can live in PSRAM, internal memory is scarce
    return s_task || xTaskCreatePinnedToCoreWithCaps(upload_task, "meet_up", 8192, NULL, 2, &s_task, 1,
                                                     MALLOC_CAP_SPIRAM) == pdPASS;
}
