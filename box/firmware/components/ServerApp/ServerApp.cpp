#include "ServerApp.hpp"
#include "box_lang.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include "box_config.h"
#include "box_service.h"
#include "box_ui.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "server_view.h"
#include "voice_engine.h"
#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "ServerApp"
#include "esp_lib_utils.h"

LV_IMG_DECLARE(img_app_voice);
extern "C" bool box_wg_enabled(void);
extern "C" bool box_wg_connected(void);

namespace esp_brookesia::apps {

static_assert(SERVER_ROWS == CFG_SERVERS);

enum State : int { CHECKING, OK, SILENT, NO_WIFI, TUNNEL_LATER, TUNNEL_WAIT };
static std::atomic<int> s_state[CFG_SERVERS];
static std::atomic<int64_t> s_checked;      // end of the last round
static std::atomic<bool> s_running;
static TaskHandle_t s_task;
static int s_wanted;                        // tapped, the engine has not changed over yet
static int64_t s_refused;                   // tapped while recording

static State check(int i)
{
    const cfg_server_t *s = cfg_server_at(i, nullptr);
    if (!s) return CHECKING;
    wifi_ap_record_t ap = {};
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return NO_WIFI;
    // The tunnel is only up while a server behind it is in use
    if (box_wg_enabled() && cfg_behind_tunnel(s->url) && !box_wg_connected()) {
        return s == cfg_server() ? TUNNEL_WAIT : TUNNEL_LATER;
    }
    char url[96];
    snprintf(url, sizeof(url), "%s/health", s->url);   // without the token
    esp_http_client_config_t cfg = {};
    cfg.url = url;
    cfg.timeout_ms = 2500;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return SILENT;
    const bool ok = esp_http_client_perform(c) == ESP_OK && esp_http_client_get_status_code(c) == 200;
    esp_http_client_cleanup(c);
    return ok ? OK : SILENT;
}

static void check_task(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (int i = 0; cfg_server_at(i, nullptr); i++) s_state[i] = check(i);
        s_checked = esp_timer_get_time();
        s_running = false;
    }
}

static void check_if_old(int64_t max_age_us)
{
    static const cfg_server_t *checked;   // changes with the list: the states are by position
    if (const cfg_server_t *first = cfg_server_at(0, nullptr); first != checked) {
        checked = first;
        for (auto &s : s_state) s = CHECKING;
        s_checked = 0;
    }
    if (s_running || !s_task || (s_checked && esp_timer_get_time() - s_checked < max_age_us)) return;
    s_running = true;
    xTaskNotifyGive(s_task);
}

static const char *state_text(int state, uint32_t *color)
{
    *color = UI_DIM;
    switch (state) {
    case OK: *color = UI_OK; return tr("reachable");
    case SILENT: *color = UI_BAD; return tr("not reachable");
    case NO_WIFI: return tr("no Wi-Fi");
    case TUNNEL_LATER: return tr("through WireGuard");
    case TUNNEL_WAIT: return tr("WireGuard is connecting …");
    default: return tr("checking …");
    }
}

const char *ServerApp::tileIcon() { return ui_place_symbol(cfg_server_place(cfg_server_id())); }

void ServerApp::tileStatus(char *out, size_t n)
{
    check_if_old(30 * 1000000LL);
    int i = 0;
    while (cfg_server_at(i, nullptr) && cfg_server_at(i, nullptr) != cfg_server()) i++;
    uint32_t color;
    if (cfg_server_at(i, nullptr)) snprintf(out, n, "%s\n%s", cfg_server()->name, state_text(s_state[i], &color));
}

void ServerApp::refresh(bool force)
{
    static server_row_t shown[CFG_SERVERS];
    static char shown_note[160];
    check_if_old(5 * 1000000LL);
    server_row_t rows[CFG_SERVERS] = {};
    int n = 0;
    const int active = cfg_server_id();
    if (s_wanted == active) {
        s_wanted = 0;
        s_checked = 0;   // the tunnel may be going up or down now
    }
    while (const cfg_server_t *s = cfg_server_at(n, &rows[n].id)) {
        server_row_t &r = rows[n];
        strlcpy(r.name, s->name, sizeof(r.name));
        strlcpy(r.state, state_text(s_state[n], &r.color), sizeof(r.state));
        r.place = cfg_server_place(r.id);
        r.active = r.id == (s_wanted ? s_wanted : active);
        if (++n == CFG_SERVERS) break;
    }
    const char *note = "";
    if (esp_timer_get_time() - s_refused < 4 * 1000000LL && s_refused) {
        note = tr("Recording right now, tap again in a moment");
    } else if (ve_server_silent()) {
        note = tr("It does not answer, so you stay with this one");
    } else if (n == 0) {
        note = tr("No server set up yet:\nSettings, then Setup");
    } else if (n == 1) {
        note = tr("Add more servers under\nSettings, then Setup");
    }
    if (!force && memcmp(rows, shown, sizeof(rows)) == 0 && strcmp(note, shown_note) == 0) return;
    memcpy(shown, rows, sizeof(rows));
    strlcpy(shown_note, note, sizeof(shown_note));
    server_view_set(rows, n, note);
}

static void pick(int id)
{
    if (id == cfg_server_id()) return;
    if (ve_use_server(id)) {
        s_wanted = id;
        s_refused = 0;
    } else {
        s_refused = esp_timer_get_time();
    }
}

ServerApp *ServerApp::requestInstance()
{
    static ServerApp *instance = new ServerApp();
    return instance;
}

ServerApp::ServerApp() : App(tr("Server"), &img_app_voice, true, false, false) {}

bool ServerApp::init(void)
{
    // HTTP only, no flash access: the stack can live in PSRAM, internal memory is scarce
    return xTaskCreatePinnedToCoreWithCaps(check_task, "server_check", 6144, nullptr, 2, &s_task, 1, MALLOC_CAP_SPIRAM) == pdPASS;
}

static lv_timer_t *s_timer;

void ServerApp::show(lv_obj_t *screen)
{
    hide();
    s_wanted = 0;
    s_refused = 0;
    server_view_create(screen, pick);
    refresh(true);
    s_timer = lv_timer_create([](lv_timer_t *) { refresh(false); }, 250, nullptr);
}

void ServerApp::hide()
{
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = nullptr;
}

bool ServerApp::run(void)
{
    show(lv_screen_active());
    return s_timer != nullptr;
}

bool ServerApp::resume(void)   // meanwhile the settings may have shown it
{
    lv_obj_clean(lv_screen_active());
    return run();
}

bool ServerApp::back(void)
{
    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");
    return true;
}

bool ServerApp::close(void)
{
    hide();
    return true;
}

} // namespace esp_brookesia::apps
