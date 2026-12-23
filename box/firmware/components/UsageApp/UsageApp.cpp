// Quota app for the box: vendor + quotas from the server.
#include <cstdio>
#include "box_lang.h"
#include <cstring>
#include <ctime>
#include "lvgl.h"
#include "esp_brookesia.hpp"
#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_timer.h"
#include "esp_event.h"
#include "esp_netif_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "box_config.h"
#include "box_service.h"
#include "box_ui.h"
#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "UsageApp"
#include "esp_lib_utils.h"
#include "UsageApp.hpp"
#include "usage_view.hpp"
#include "usage_text.h"

#define APP_NAME tr("Quota")

LV_IMG_DECLARE(img_app_usage);
static const char *TAG = "usage";

namespace esp_brookesia::apps {

static constexpr uint32_t REFRESH_MS = 60 * 1000;
static constexpr int MAX_LIMITS = 4;

// ------------------------------------------------------------------ Data (fetching task <-> LVGL)

struct Limit {
    char id[24];
    char label[32];
    int64_t window_s;      // length of the period, 0 = unknown
    float used;            // 0..1, <0 = unknown
    int64_t resets_at;     // Unix time, 0 = unknown
    bool blocked;          // status != allowed
    char value[16];        // instead of percent, e.g. money: "$191"
    char of[24];           // "of $300"
};

struct Usage {
    uint32_t seq;
    bool have;             // have had data before
    char name[32];
    int n;
    Limit limits[MAX_LIMITS];
    int64_t server_now;    // server time of the request (updated + age_s, otherwise local time)
    int64_t fetched_us;    // esp_timer of the request
    int64_t age_s;         // age of the data at the request
    char error[96];
    bool loading;
};

static Usage s_usage;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static volatile bool s_force;

static bool fetch(Usage &u)
{
    // Away from home only when the tunnel is up: before, the token might go to a stranger's device
    for (int i = 0; i < 40 && !box_server_path(); i++) vTaskDelay(pdMS_TO_TICKS(500));
    const cfg_server_t *s = cfg_server();
    if (!s->url[0] || !box_server_path()) {
        snprintf(u.error, sizeof(u.error), s->url[0] ? tr("Server not reachable") : tr("No server set up"));
        return false;
    }
    char url[160];
    snprintf(url, sizeof(url), "%s/api/box/usage%s", s->url, s_force ? "?refresh=1" : "");
    esp_http_client_config_t cfg = {.url = url, .timeout_ms = 20000, .buffer_size = 2048};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {   // out of memory
        snprintf(u.error, sizeof(u.error), "%s", tr("Server not reachable"));
        return false;
    }
    char auth[160];
    snprintf(auth, sizeof(auth), "Bearer %s", s->token);
    esp_http_client_set_header(c, "Authorization", auth);
    static char body[4096];
    int n = 0, status = 0;
    if (esp_http_client_open(c, 0) == ESP_OK) {
        esp_http_client_fetch_headers(c);
        status = esp_http_client_get_status_code(c);
        int r;
        while (n < (int)sizeof(body) - 1 && (r = esp_http_client_read(c, body + n, sizeof(body) - 1 - n)) > 0) {
            n += r;
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    body[n] = 0;
    if (status != 200) {
        snprintf(u.error, sizeof(u.error), status ? tr("Server: HTTP %d") : tr("Server not reachable"), status);
        return false;
    }
    cJSON *root = cJSON_Parse(body);
    if (!root) {
        snprintf(u.error, sizeof(u.error), tr("Answer not readable"));
        return false;
    }
    const cJSON *name = cJSON_GetObjectItem(root, "name");
    snprintf(u.name, sizeof(u.name), "%s", cJSON_IsString(name) ? name->valuestring : "LLM");
    const cJSON *updated = cJSON_GetObjectItem(root, "updated");
    const cJSON *age = cJSON_GetObjectItem(root, "age_s");
    u.age_s = cJSON_IsNumber(age) ? (int64_t)age->valuedouble : -1;
    u.server_now = (cJSON_IsNumber(updated) && u.age_s >= 0) ? (int64_t)updated->valuedouble + u.age_s
                                                            : (int64_t)time(nullptr);
    u.fetched_us = esp_timer_get_time();
    u.n = 0;
    const cJSON *limits = cJSON_GetObjectItem(root, "limits");
    const cJSON *l;
    cJSON_ArrayForEach(l, limits) {
        if (u.n >= MAX_LIMITS) break;
        Limit &x = u.limits[u.n++];
        const cJSON *label = cJSON_GetObjectItem(l, "label");
        const cJSON *used = cJSON_GetObjectItem(l, "used");
        const cJSON *reset = cJSON_GetObjectItem(l, "resets_at");
        const cJSON *st = cJSON_GetObjectItem(l, "status");
        const cJSON *id = cJSON_GetObjectItem(l, "id");
        const cJSON *win = cJSON_GetObjectItem(l, "window_s");
        snprintf(x.id, sizeof(x.id), "%s", cJSON_IsString(id) ? id->valuestring : "");
        x.window_s = cJSON_IsNumber(win) ? (int64_t)win->valuedouble
                   : strcmp(x.id, "five_hour") == 0 ? 5 * 3600
                   : strncmp(x.id, "seven_day", 9) == 0 ? 7 * 86400 : 0;   // older server without window_s
        snprintf(x.label, sizeof(x.label), "%s", cJSON_IsString(label) ? label->valuestring : "?");
        x.used = cJSON_IsNumber(used) ? (float)used->valuedouble : -1.0f;
        x.resets_at = cJSON_IsNumber(reset) ? (int64_t)reset->valuedouble : 0;
        const cJSON *value = cJSON_GetObjectItem(l, "value");
        const cJSON *of = cJSON_GetObjectItem(l, "of");
        snprintf(x.value, sizeof(x.value), "%s", cJSON_IsString(value) ? value->valuestring : "");
        snprintf(x.of, sizeof(x.of), "%s", cJSON_IsString(of) ? of->valuestring : "");
        x.blocked = cJSON_IsString(st) && strcmp(st->valuestring, "allowed") != 0;
    }
    const cJSON *err = cJSON_GetObjectItem(root, "error");
    snprintf(u.error, sizeof(u.error), "%s", cJSON_IsString(err) ? err->valuestring : "");
    cJSON_Delete(root);
    return true;
}

void UsageApp::fetchTask(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_usage.loading = true;
        s_usage.seq++;
        Usage work = s_usage;
        xSemaphoreGive(s_lock);

        const int server = cfg_server_id();
        bool ok = fetch(work);
        if (server != cfg_server_id()) {   // switched meanwhile: belongs to the old one
            xTaskNotifyGive(xTaskGetCurrentTaskHandle());
            continue;
        }
        s_force = false;
        ESP_LOGI(TAG, "request %s: %d limits %s", ok ? "ok" : "failed", work.n, work.error);

        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (ok) {
            work.have = true;
            s_usage = work;
        } else {
            snprintf(s_usage.error, sizeof(s_usage.error), "%s", work.error);   // the old values stay
        }
        s_usage.loading = false;
        s_usage.seq++;
        xSemaphoreGive(s_lock);
    }
}

// ------------------------------------------------------------------ App

UsageApp *UsageApp::_instance = nullptr;

UsageApp *UsageApp::requestInstance()
{
    if (_instance == nullptr) {
        _instance = new UsageApp();
    }
    return _instance;
}

// New Wi-Fi connection (also after waking up): get the quota again soon
static void on_got_ip(void *, esp_event_base_t, int32_t, void *)
{
    if (s_task) xTaskNotifyGive(s_task);
}

UsageApp::UsageApp() : App(APP_NAME, &img_app_usage, true, false, false) {}

UsageApp::~UsageApp() {}

bool UsageApp::init(void)
{
    s_lock = xSemaphoreCreateMutex();
    xTaskCreate(fetchTask, "usage_fetch", 6144, nullptr, 3, &s_task);
    if (esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, nullptr) != ESP_OK)
        ESP_LOGW("usage", "Wi-Fi event not registered");
    return s_lock && s_task;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_hex(color), LV_PART_MAIN);
    lv_label_set_text(l, text);
    return l;
}

static int64_t now_estimate(const Usage &u)
{
    if (!u.have) {
        return (int64_t)time(nullptr);
    }
    return u.server_now + (esp_timer_get_time() - u.fetched_us) / 1000000;
}

// Share of the period that is over (for the white mark), <0 = unknown
static float elapsed_frac(const Limit &x, int64_t now)
{
    if (x.window_s <= 0 || x.resets_at <= 0) return -1.0f;
    float f = 1.0f - (float)(x.resets_at - now) / (float)x.window_s;
    return f < 0 ? 0 : (f > 1 ? 1 : f);
}

static lv_obj_t *dot(lv_obj_t *parent, uint32_t color, int w, int h, int radius)
{
    lv_obj_t *d = lv_obj_create(parent);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, w, h);
    lv_obj_set_style_radius(d, radius, 0);
    lv_obj_set_style_bg_color(d, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    return d;
}

static constexpr int RCX = 240, RCY = 218;   // centre of the rings

bool UsageApp::run(void)
{
    lv_obj_t *screen = lv_scr_act();
    ui_set_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen, tapCb, LV_EVENT_CLICKED, this);

    _title = label(screen, ui_font(28), UI_FG, tr("Quota"));
    lv_obj_set_pos(_title, 26, 20);
    _age = label(screen, ui_font(16), UI_DIM, "");
    lv_obj_align(_age, LV_ALIGN_TOP_RIGHT, -26, 30);

    // Two rings: outside 5 hours, inside week
    ui_ring_create(&_ring[0], screen, RCX, RCY, 300, 22, 0, true);
    ui_ring_create(&_ring[1], screen, RCX, RCY, 236, 22, 1, true);

    _val = label(screen, ui_font(40), ui_theme()->ring[0], "");
    _sub = label(screen, ui_font(16), UI_DIM, "");
    _val2 = label(screen, ui_font(20), ui_theme()->ring[1], "");
    for (lv_obj_t *l : {_val, _sub, _val2}) {
        lv_obj_set_width(l, 160);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_set_pos(_val, RCX - 80, RCY - 48);
    lv_obj_set_pos(_sub, RCX - 80, RCY + 2);
    lv_obj_set_pos(_val2, RCX - 80, RCY + 26);

    // Bottom line: reset 5 hours, legend of the mark, reset week
    _foot = lv_obj_create(screen);
    lv_obj_remove_style_all(_foot);
    lv_obj_set_size(_foot, 436, 28);
    lv_obj_align(_foot, LV_ALIGN_BOTTOM_MID, 0, -14);
    lv_obj_set_flex_flow(_foot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(_foot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(_foot, LV_OBJ_FLAG_EVENT_BUBBLE);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *item = lv_obj_create(_foot);
        lv_obj_remove_style_all(item);
        lv_obj_set_size(item, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(item, 7, 0);
        lv_obj_add_flag(item, LV_OBJ_FLAG_EVENT_BUBBLE);
        if (i == 1) {
            dot(item, UI_FG, 2, 12, 0);
            label(item, ui_font(16), UI_DIM, tr("Time"));
        } else {
            dot(item, i == 0 ? ui_theme()->ring[0] : ui_theme()->ring[1], 10, 10, ui_radius(LV_RADIUS_CIRCLE));
            _reset[i / 2] = label(item, ui_font(16), UI_DIM, "");
        }
    }

    _seen_seq = UINT32_MAX;
    _last_fetch_ms = lv_tick_get();
    xTaskNotifyGive(s_task);
    rebuild();
    _timer = lv_timer_create(timerCb, 1000, this);
    return _timer != nullptr;
}

void UsageApp::rebuild(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    Usage u = s_usage;
    xSemaphoreGive(s_lock);
    _seen_seq = u.seq;

    char buf[64];
    lv_label_set_text(_title, u.have ? u.name : tr("Quota"));
    if (!u.have) {
        lv_label_set_text(_val, "");
        lv_label_set_text(_sub, u.loading ? tr("Loading ...") : u.error);
        lv_label_set_text(_val2, "");
        for (int i = 0; i < 2; i++) {
            ui_ring_set(&_ring[i], 0, -1, false);
            lv_label_set_text(_reset[i], "");
        }
        tickFooter();
        return;
    }
    int64_t now = now_estimate(u);
    for (int i = 0; i < 2; i++) {
        if (i >= u.n) {
            ui_ring_set(&_ring[i], 0, -1, false);
            lv_obj_add_flag(_ring[i].arc, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(_reset[i], "");
            if (i == 1) lv_obj_add_flag(lv_obj_get_parent(_reset[i]), LV_OBJ_FLAG_HIDDEN);   // with its dot
            continue;
        }
        lv_obj_remove_flag(_ring[i].arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(lv_obj_get_parent(_reset[i]), LV_OBJ_FLAG_HIDDEN);
        const Limit &x = u.limits[i];
        bool alarm = x.blocked || x.used >= 0.9f;
        ui_ring_set(&_ring[i], x.used, elapsed_frac(x, now), alarm);
        reset_text(buf, sizeof(buf), x.resets_at, now);
        lv_label_set_text(_reset[i], x.blocked ? tr("used up") : buf);
    }
    const Limit &a = u.limits[0];
    used_text(buf, sizeof(buf), u.n > 0 ? a.used : -1, u.n > 0 ? a.value : "");
    lv_label_set_text(_val, buf);
    lv_obj_set_style_text_color(_val, lv_color_hex(a.blocked || a.used >= 0.9f ? UI_BAD : ui_theme()->ring[0]), 0);
    if (u.n > 0 && a.value[0]) snprintf(buf, sizeof(buf), "%s", a.of[0] ? a.of : a.label);
    else snprintf(buf, sizeof(buf), tr("%s used"), u.n > 0 ? a.label : "");
    lv_label_set_text(_sub, buf);
    if (u.n > 1 && (u.limits[1].used >= 0 || u.limits[1].value[0])) {
        char used[24];
        used_text(used, sizeof(used), u.limits[1].used, u.limits[1].value);
        snprintf(buf, sizeof(buf), "%s %s", used, u.limits[1].label);
    } else if (u.n == 1 && a.value[0] && a.used >= 0) {
        used_text(buf, sizeof(buf), a.used, "");
    } else {
        buf[0] = 0;
    }
    lv_label_set_text(_val2, buf);
    tickFooter();
}

void UsageApp::tickFooter(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    Usage u = s_usage;
    xSemaphoreGive(s_lock);
    char buf[160];
    if (u.loading && u.have) {
        snprintf(buf, sizeof(buf), tr("loading ..."));
    } else if (u.have) {
        int64_t age = (u.age_s > 0 ? u.age_s : 0) + (esp_timer_get_time() - u.fetched_us) / 1000000;
        if (u.error[0]) snprintf(buf, sizeof(buf), tr("Error"));
        else if (age < 60) snprintf(buf, sizeof(buf), tr("just now"));
        else snprintf(buf, sizeof(buf), tr("%d min ago"), (int)(age / 60));
    } else {
        buf[0] = 0;
    }
    lv_label_set_text(_age, buf);
    lv_obj_align(_age, LV_ALIGN_TOP_RIGHT, -26, 30);
}

void UsageApp::timerCb(lv_timer_t *timer)
{
    auto *self = static_cast<UsageApp *>(lv_timer_get_user_data(timer));
    if (!self || !self->_title) return;
    if (lv_tick_elaps(self->_last_fetch_ms) >= REFRESH_MS) {
        self->_last_fetch_ms = lv_tick_get();
        xTaskNotifyGive(s_task);
    }
    static uint32_t n = 0;
    if (s_usage.seq != self->_seen_seq || ++n % 30 == 0) {   // new data, or the time left has to be updated
        self->rebuild();
    } else {
        self->tickFooter();
    }
}

void UsageApp::tapCb(lv_event_t *e)
{
    auto *self = static_cast<UsageApp *>(lv_event_get_user_data(e));
    if (!self) return;
    s_force = true;
    self->_last_fetch_ms = lv_tick_get();
    xTaskNotifyGive(s_task);
}

bool UsageApp::back(void)
{
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool UsageApp::close(void)
{
    if (_timer) {
        lv_timer_delete(_timer);
        _timer = nullptr;
    }
    _title = _age = _val = _sub = _val2 = _foot = nullptr;
    _reset[0] = _reset[1] = nullptr;
    return true;
}

// ------------------------------------------------------------------ Data for the start screen

void usage_view(UsageView &v)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    Usage u = s_usage;
    xSemaphoreGive(s_lock);
    v.seq = u.seq;
    v.have = u.have;
    v.loading = u.loading;
    snprintf(v.name, sizeof(v.name), "%s", u.have ? u.name : tr("Quota"));
    v.n = u.n < 2 ? u.n : 2;
    int64_t now = now_estimate(u);
    for (int i = 0; i < v.n; i++) {
        const Limit &x = u.limits[i];
        snprintf(v.l[i].label, sizeof(v.l[i].label), "%s", x.label);
        v.l[i].used = x.used;
        snprintf(v.l[i].value, sizeof(v.l[i].value), "%s", x.value);
        snprintf(v.l[i].of, sizeof(v.l[i].of), "%s", x.of);
        v.l[i].elapsed = elapsed_frac(x, now);
        v.l[i].blocked = x.blocked;
        reset_text(v.l[i].reset, sizeof(v.l[i].reset), x.resets_at, now);
    }
}

void usage_server_changed(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint32_t seq = s_usage.seq + 1;
    s_usage = {};
    s_usage.seq = seq;
    xSemaphoreGive(s_lock);
    usage_request_refresh();
}

void usage_request_refresh(void)
{
    if (s_task) xTaskNotifyGive(s_task);
}

} // namespace esp_brookesia::apps
