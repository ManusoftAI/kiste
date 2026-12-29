#include "box_service.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_lv_adapter.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_wireguard.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "lwip/inet.h"
#include "lwip/tcpip.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/udp.h"
#include "esp_attr.h"
#include "esp_mac.h"
#include "box_config.h"
#include "box_tune.h"
#include "box_lang.h"
#include "box_setup.h"
#include "update_choice.h"
#include "setup_api.h"

static const char *TAG = "box";
const char *box_crash_report(void);   // box_crash.c

// ------------------------------------------------------------------ network state

#define BIT_GOT_IP BIT0
static EventGroupHandle_t s_net;
static char s_ip[16];

bool box_wifi_at_home(void);
bool box_wg_enabled(void);
bool box_wg_connected(void);
void box_wg_notify(void);
static TaskHandle_t s_ota_task;
static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        xEventGroupSetBits(s_net, BIT_GOT_IP);
        if (s_ota_task && box_wg_enabled()) xTaskNotifyGive(s_ota_task);  // reach the server through the tunnel
        box_wg_notify();                                                  // set up or take down the tunnel
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_net, BIT_GOT_IP);
        box_wg_notify();
    }
}

// ------------------------------------------------------------------ Updates

static bool s_valid_marked;
static char s_ota_msg[64] = "-";
static int s_ota_percent;
static volatile bool s_ota_active, s_ota_restarting;

void box_ota_get_progress(box_ota_progress_t *out)
{
    out->active = s_ota_active;
    out->percent = s_ota_percent;
    out->restarting = s_ota_restarting;
}

bool box_ota_busy(void) { return s_ota_active || s_ota_restarting; }

const char *box_version(void) { return esp_app_get_description()->version; }

// Why the box last restarted (for /info and the report to the server)
static const char *reset_reason(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT: return "wdt";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_USB: return "usb";
    default: return "other";
    }
}
// Without a server an address where nothing answers at once: so nobody has to treat this case separately
const char *box_server_url(void) { return cfg_server()->url[0] ? cfg_server()->url : "http://127.0.0.1:9"; }
const char *box_token(void) { return cfg_server()->token; }
// Goes along with every question, so that each box only reads out the answers to its own ones
const char *box_device(void)
{
    static char id[7];
    if (!id[0]) {
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        snprintf(id, sizeof(id), "%02x%02x%02x", mac[3], mac[4], mac[5]);
    }
    return id;
}
// Updates, state and log always go through the first server: otherwise a second one with an older version would
// install its firmware, and somebody else's would get the log.
static const char *home_url(void) { return cfg_server_home()->url; }
bool box_wg_wanted(void) { return box_wg_enabled() && cfg_behind_tunnel(box_server_url()); }
bool box_server_path(void) { return !box_wg_wanted() || box_wg_connected(); }
bool box_home_path(void) { return home_url()[0] && (!box_wg_enabled() || !cfg_behind_tunnel(home_url()) || box_wg_connected()); }
static bool set_auth(esp_http_client_handle_t c, const cfg_server_t *s)
{
    char auth[160];
    snprintf(auth, sizeof(auth), "Bearer %s", s->token);
    return esp_http_client_set_header(c, "Authorization", auth) == ESP_OK;
}

static void mark_valid(const char *why)
{
    if (s_valid_marked) return;
    s_valid_marked = true;
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK &&
        st == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "new version confirmed (%s)", why);
    }
}

static volatile bool s_ota_asked;   // POST /ota
static const char *failed_version(void)
{
    static esp_app_desc_t d;
    const esp_partition_t *p = esp_ota_get_last_invalid_partition();
    return p && esp_ota_get_partition_description(p, &d) == ESP_OK ? d.version : NULL;
}

static bool fetch_manifest(char *version, size_t vlen)
{
    const cfg_server_t *s = cfg_server_home();
    char url[256];
    snprintf(url, sizeof(url), "%s/api/box/firmware?config=1&version=%s&ip=%s&reset=%s", s->url, box_version(), s_ip,
             reset_reason());
    esp_http_client_config_t cfg = {.url = url, .timeout_ms = 8000};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    set_auth(c, s);
    bool ok = false;
    char buf[1024] = {0};
    if (esp_http_client_open(c, 0) == ESP_OK) {
        esp_http_client_fetch_headers(c);
        int status = esp_http_client_get_status_code(c);
        int n = esp_http_client_read_response(c, buf, sizeof(buf) - 1);
        cJSON *j = n > 0 ? cJSON_Parse(buf) : NULL;
        const cJSON *v = cJSON_GetObjectItem(j, "version"), *tz = cJSON_GetObjectItem(j, "tz");
        if (cJSON_IsString(tz) && strcmp(tz->valuestring, cfg_tz()) != 0 && cfg_tz_set(tz->valuestring)) {
            ESP_LOGI(TAG, "time zone of the server: %s", cfg_tz());
            setenv("TZ", cfg_tz(), 1);
            tzset();
        }
        if (cfg_tunes_set(cJSON_GetObjectItem(j, "config"))) ESP_LOGI(TAG, "new settings from the server");
        if (status == 200) {   // a server without firmware is reached as well
            strlcpy(version, cJSON_IsString(v) ? v->valuestring : "", vlen);
            ok = true;
        } else if (status != 200) {
            ESP_LOGW(TAG, "manifest: HTTP %d", status);
        }
        cJSON_Delete(j);
    }
    esp_http_client_cleanup(c);
    return ok;
}

static const cfg_server_t *s_ota_server;
static esp_err_t ota_http_init(esp_http_client_handle_t c)
{
    return set_auth(c, s_ota_server) ? ESP_OK : ESP_FAIL;
}

static void (*s_ota_start_cb)(void);
void box_service_set_ota_start_cb(void (*cb)(void)) { s_ota_start_cb = cb; }

// Do not load or restart in the middle of a conversation: the restart would cut off recording or answer
static bool (*s_busy_cb)(void);
void box_service_set_busy_cb(bool (*cb)(void)) { s_busy_cb = cb; }
static volatile bool s_no_restart;
void box_service_no_restart(bool on) { s_no_restart = on; }
static bool busy(void) { return s_no_restart || box_setup_active() || (s_busy_cb && s_busy_cb()); }
// Longer than the longest recording (MAX_REC_SD_S), but not forever: an answer may stay paused for hours
#define QUIET_WAIT_S (15 * 60)
static void wait_until_quiet(int max_s)
{
    if (!busy()) return;
    ESP_LOGI(TAG, "update waits until the conversation or the setup is over");
    for (int i = 0; i < max_s && busy(); i += !s_no_restart) vTaskDelay(pdMS_TO_TICKS(1000));
}

// A download that broke off goes on where it stopped at the next attempt (Range), as long as it is the same
// version. A change of the access point once broke an update at 17 %, and it started
// from the beginning. Up to 5 attempts each time, 3 s in between.
static char s_res_ver[32];
static int s_res_bytes;

static void do_update(const char *ver)
{
    char url[160];
    s_ota_server = cfg_server_home();
    snprintf(url, sizeof(url), "%s/api/box/firmware.bin", s_ota_server->url);
    if (strcmp(ver, s_res_ver) != 0) {
        strlcpy(s_res_ver, ver, sizeof(s_res_ver));
        s_res_bytes = 0;
    }
    wait_until_quiet(QUIET_WAIT_S);
    s_ota_percent = 0;
    strlcpy(s_ota_msg, "loading the update", sizeof(s_ota_msg));
    s_ota_active = true;
    if (s_ota_start_cb) s_ota_start_cb();
    // Power saving off: with it an update once ran at ~3 KB/s and hung for minutes.
    // A meeting does not switch it on meanwhile (box_ota_busy).
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_https_ota_handle_t h = NULL;
    esp_err_t r = ESP_FAIL;
    for (int attempt = 1; attempt <= 5; attempt++) {
        if (attempt > 1) {
            ESP_LOGW(TAG, "update: attempt %d, going on from %d bytes", attempt, s_res_bytes);
            vTaskDelay(pdMS_TO_TICKS(3000));
            xEventGroupWaitBits(s_net, BIT_GOT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(20000));
        }
        esp_http_client_config_t http = {.url = url, .timeout_ms = 15000, .keep_alive_enable = true,
                                         .buffer_size = 4096};
        esp_https_ota_config_t cfg = {.http_config = &http, .http_client_init_cb = ota_http_init,
                                      .ota_resumption = true, .ota_image_bytes_written = (size_t)s_res_bytes};
        h = NULL;
        if (esp_https_ota_begin(&cfg, &h) != ESP_OK) {
            r = ESP_FAIL;
            continue;
        }
        const int start = esp_https_ota_get_image_len_read(h);   // 0 or the position to go on from
        const int total = start + esp_https_ota_get_image_size(h);
        for (;;) {
            // Stop output to the display while a piece is written to flash: once a display SPI interrupt
            // hit exactly the moment when the caches were switched on again after writing flash
            // (spi_intr -> spi_bus_lock_bg_exit, null pointer, crash in box_ota). With the LVGL lock no
            // new transfer to the display starts; between the pieces the progress bar goes on.
            const bool locked = esp_lv_adapter_lock(200) == ESP_OK;
            r = esp_https_ota_perform(h);
            if (locked) esp_lv_adapter_unlock();
            if (r != ESP_ERR_HTTPS_OTA_IN_PROGRESS) break;
            if (total > 0) s_ota_percent = esp_https_ota_get_image_len_read(h) * 100 / total;
        }
        if (r == ESP_OK && esp_https_ota_is_complete_data_received(h)) break;
        s_res_bytes = esp_https_ota_get_image_len_read(h);   // this much is in flash already
        esp_https_ota_abort(h);
        h = NULL;
        r = ESP_FAIL;
    }
    if (r != ESP_OK || h == NULL) {
        s_ota_active = false;
        strlcpy(s_ota_msg, "download broke off", sizeof(s_ota_msg));
        return;
    }
    s_res_ver[0] = 0;   // completely loaded: another attempt starts from the beginning again
    s_res_bytes = 0;
    const bool locked = esp_lv_adapter_lock(1000) == ESP_OK;   // writes as well (check, boot partition)
    const esp_err_t fin = esp_https_ota_finish(h);
    if (locked) esp_lv_adapter_unlock();
    if (fin != ESP_OK) {
        s_ota_active = false;
        strlcpy(s_ota_msg, "image not valid", sizeof(s_ota_msg));
        return;
    }
    strlcpy(s_ota_msg, "done, restarting", sizeof(s_ota_msg));
    s_ota_percent = 100;
    wait_until_quiet(QUIET_WAIT_S);   // started while loading
    s_ota_restarting = true;
    ESP_LOGI(TAG, "update done, restarting");
    vTaskDelay(pdMS_TO_TICKS(2000));   // time to show "restarting"
    esp_restart();
}


// ------------------------------------------------------------------ WireGuard (in every Wi-Fi except at home)
// Own task: sets up the tunnel as soon as the box is in a foreign Wi-Fi and the switch "WireGuard"
// is on, takes it down when it is back in the home Wi-Fi, and tries again after errors.

static wireguard_ctx_t s_wg_ctx;
static bool s_wg_up;                 // the tunnel interface exists (only wg_task touches it)
static volatile bool s_wg_connected; // handshake with the router done, the home network goes through the tunnel
static bool s_sntp_started;
static TaskHandle_t s_wg_task;
static char s_wg_msg[48] = N_("off");
static portMUX_TYPE s_wg_lock = portMUX_INITIALIZER_UNLOCKED;

static void wg_msg(const char *m)
{
    portENTER_CRITICAL(&s_wg_lock);
    bool changed = strcmp(s_wg_msg, m) != 0;
    if (changed) strlcpy(s_wg_msg, m, sizeof(s_wg_msg));
    portEXIT_CRITICAL(&s_wg_lock);
    if (changed) ESP_LOGI(TAG, "WireGuard: %s", m);
}

// For the Wi-Fi settings and /info
void box_wg_status(char *out, size_t n)
{
    portENTER_CRITICAL(&s_wg_lock);
    strlcpy(out, s_wg_msg, n);
    portEXIT_CRITICAL(&s_wg_lock);
}
bool box_wg_connected(void) { return s_wg_connected; }
void box_wg_notify(void) { if (s_wg_task) xTaskNotifyGive(s_wg_task); }

// The WireGuard library calls lwIP directly (netif, DNS, timers, UDP). Only the lwIP thread may do that,
// or whoever holds LOCK_TCPIP_CORE; without the lock the box crashed in the first foreign Wi-Fi.
#define WG_LOCKED(expr) ({ LOCK_TCPIP_CORE(); __typeof__(expr) _r = (expr); UNLOCK_TCPIP_CORE(); _r; })

// Measuring points (linker --wrap): encrypted packets to the router and decrypted ones out of the tunnel
static volatile uint32_t s_wg_tx, s_wg_rx;
static volatile uint16_t s_wg_port;   // 0 = no tunnel
err_t __real_udp_sendto_if(struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *dst_ip, u16_t dst_port,
                           struct netif *netif);
err_t __wrap_udp_sendto_if(struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *dst_ip, u16_t dst_port,
                           struct netif *netif)
{
    if (dst_port == s_wg_port) s_wg_tx++;
    return __real_udp_sendto_if(pcb, p, dst_ip, dst_port, netif);
}
err_t __real_ip_input(struct pbuf *p, struct netif *inp);
err_t __wrap_ip_input(struct pbuf *p, struct netif *inp)   // only the WireGuard interface delivers through ip_input
{
    s_wg_rx++;
    return __real_ip_input(p, inp);
}
static char s_wg_diag[96] = "";

// Where does a packet to the server go right now?
static void wg_diag(void)
{
    ip4_addr_t dst;
    const char *h = strstr(box_server_url(), "://");
    char host[32] = {0};
    if (h) { h += 3; size_t i = 0; while (h[i] && h[i] != ':' && h[i] != '/' && i < sizeof(host) - 1) { host[i] = h[i]; i++; } }
    if (!ip4addr_aton(host, &dst)) return;
    LOCK_TCPIP_CORE();
    struct netif *r = ip4_route(&dst);
    struct netif *d = netif_default;
    char rn[8] = "-", dn[8] = "-";
    if (r) snprintf(rn, sizeof(rn), "%c%c%u", r->name[0], r->name[1], r->num);
    if (d) snprintf(dn, sizeof(dn), "%c%c%u", d->name[0], d->name[1], d->num);
    bool wg_link = s_wg_ctx.netif && netif_is_up(s_wg_ctx.netif) && netif_is_link_up(s_wg_ctx.netif);
    UNLOCK_TCPIP_CORE();
    snprintf(s_wg_diag, sizeof(s_wg_diag), "route %s via %s, default %s, wg_link %d, tx %lu rx %lu", host, rn, dn,
             wg_link, (unsigned long)s_wg_tx, (unsigned long)s_wg_rx);
    ESP_LOGI(TAG, "WireGuard diagnosis: %s", s_wg_diag);
}

static void wg_down(void)
{
    s_wg_connected = false;
    if (!s_wg_up) return;
    WG_LOCKED(esp_wireguard_restore_default(&s_wg_ctx));
    WG_LOCKED(esp_wireguard_disconnect(&s_wg_ctx));
    memset(&s_wg_ctx, 0, sizeof(s_wg_ctx));
    s_wg_up = false;
    ESP_LOGI(TAG, "WireGuard off");
}

// Time: the WireGuard handshake needs a growing time stamp, otherwise the router refuses it.
// Mostly it is right already (RTC, SNTP of the settings); otherwise own SNTP, wait up to 10 s.
static bool time_ok(void)
{
    for (int i = 0; i < 20; i++) {
        if (time(NULL) > 1700000000) return true;
        if (!s_sntp_started && !esp_sntp_enabled()) {
            esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            esp_netif_sntp_init(&c);
            s_sntp_started = true;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    return false;
}

// Create the tunnel interface and start the handshake; wg_task checks afterwards whether it worked
static bool wg_up(void)
{
    const cfg_wg_t *w = cfg_wg();
    // The foreign network uses the addresses from home itself: then the local network would hide the tunnel
    ip4_addr_t net, mask;
    if (!ip4addr_aton(w->net, &net) || !ip4addr_aton(w->mask, &mask)) return false;
    esp_netif_ip_info_t ip = {0};
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!box_wifi_at_home() && sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK &&
            (ip.ip.addr & mask.addr) == net.addr) {
        wg_msg(N_("same addresses as at home, not possible"));
        return false;
    }
    if (!time_ok()) { wg_msg(N_("no time yet")); return false; }
    static wireguard_config_t cfg;   // the library keeps the pointer, so not on the stack
    cfg = (wireguard_config_t)ESP_WIREGUARD_CONFIG_DEFAULT();
    cfg.private_key = w->key;
    cfg.listen_port = 51820;
    cfg.public_key = w->peer;
    cfg.preshared_key = w->psk[0] ? w->psk : NULL;
    cfg.address = w->addr;
    cfg.netmask = w->mask;
    cfg.endpoint = w->host;
    cfg.port = w->port;
    s_wg_port = w->port;
    cfg.persistent_keepalive = 25;
    memset(&s_wg_ctx, 0, sizeof(s_wg_ctx));
    wg_msg(N_("tunnel is being set up ..."));
    esp_err_t r = WG_LOCKED(esp_wireguard_init(&cfg, &s_wg_ctx));
    if (r == ESP_OK) {
        for (int i = 0; i < 25; i++) {   // ESP_ERR_RETRY = the name of the endpoint is still being resolved (lock released in between)
            r = WG_LOCKED(esp_wireguard_connect(&s_wg_ctx));
            if (r != ESP_ERR_RETRY) break;
            vTaskDelay(pdMS_TO_TICKS(200));
        }
    }
    if (r != ESP_OK) {
        ESP_LOGW(TAG, "WireGuard does not start: %s", esp_err_to_name(r));
        wg_msg(r == ESP_ERR_RETRY ? N_("name not found") : N_("does not start"));
        if (s_wg_ctx.netif) WG_LOCKED(esp_wireguard_disconnect(&s_wg_ctx));
        memset(&s_wg_ctx, 0, sizeof(s_wg_ctx));
        return false;
    }
    // whole home network through the tunnel (fails silently if CONFIG_WIREGUARD_MAX_SRC_IPS is too small)
    if (WG_LOCKED(esp_wireguard_add_allowed_ip(&s_wg_ctx, w->net, w->mask)) != ESP_OK) {
        ESP_LOGE(TAG, "WireGuard: home network not allowed, nothing would get through");
        wg_msg(N_("home network not allowed"));
        WG_LOCKED(esp_wireguard_disconnect(&s_wg_ctx));
        memset(&s_wg_ctx, 0, sizeof(s_wg_ctx));
        return false;
    }
    s_wg_up = true;
    return true;
}

static void wg_task(void *arg)
{
    int64_t up_since = 0, next_try = 0;
    int backoff_s = 0;
    for (;;) {
        const bool online = xEventGroupGetBits(s_net) & BIT_GOT_IP;
        const bool enabled = online && box_wg_wanted();
        const int64_t now = esp_timer_get_time() / 1000000;
        if (!enabled) {
            wg_down();
            backoff_s = 0;
            next_try = 0;
            wg_msg(!online ? N_("no Wi-Fi") : N_("off"));
        } else if (!s_wg_up) {
            if (now >= next_try) {
                if (wg_up()) {
                    up_since = now;
                } else {
                    backoff_s = backoff_s ? (backoff_s * 2 > 120 ? 120 : backoff_s * 2) : 10;
                    next_try = now + backoff_s;
                }
            }
        } else if (WG_LOCKED(esp_wireguardif_peer_is_up(&s_wg_ctx)) == ESP_OK) {
            if (!s_wg_connected) {
                WG_LOCKED(esp_wireguard_set_default(&s_wg_ctx));
                s_wg_connected = true;
                backoff_s = 0;
                wg_msg(N_("tunnel is up"));
                if (s_ota_task) xTaskNotifyGive(s_ota_task);   // reach the server through the tunnel soon
            }
        } else if (s_wg_connected) {
            // keys expired, the router does not answer any more (network gone, router restarted)
            ESP_LOGW(TAG, "WireGuard: connection lost");
            wg_down();
            wg_msg(N_("connection lost"));
            next_try = now + 5;
        } else if (now - up_since > 15) {
            ESP_LOGW(TAG, "WireGuard: no handshake");
            wg_down();
            wg_msg(N_("no handshake"));
            backoff_s = backoff_s ? (backoff_s * 2 > 120 ? 120 : backoff_s * 2) : 10;
            next_try = now + backoff_s;
        }
        if (s_wg_up) wg_diag();
        // If the tunnel is up, a rare look is enough; changes (Wi-Fi, switch) wake the task at once
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_wg_connected ? 10000 : 1000));
    }
}

// Not while everything starts: the internal memory is in pieces then, and the stack of the web server took the last
// large one. Nothing was left for the keys, the box could only be switched on and off. A few seconds later there is plenty
static bool web_start(void);
static void web_start_later(void)
{
    for (int i = 0; i < 10; i++) {
        vTaskDelay(pdMS_TO_TICKS(3000));
        if (web_start()) return;
    }
}

static void ota_task(void *arg)
{
    web_start_later();
    for (;;) {
        bool reached = true;   // without Wi-Fi or a server there is nothing to hurry for
        if (xEventGroupWaitBits(s_net, BIT_GOT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(60000)) & BIT_GOT_IP) {
            // In a foreign Wi-Fi with tunnel: wait up to 20 s until it is up (the server is in the home network)
            for (int i = 0; i < 40 && home_url()[0] && !box_home_path(); i++) {
                vTaskDelay(pdMS_TO_TICKS(500));
            }
            char ver[32];
            if (!home_url()[0]) {
                strlcpy(s_ota_msg, "no server set up", sizeof(s_ota_msg));
            } else if (box_home_path() && fetch_manifest(ver, sizeof(ver))) {
                mark_valid("server reached");
                const bool asked = s_ota_asked;
                s_ota_asked = false;
                const update_choice_t choice = update_choose(box_version(), ver, failed_version(), asked);
                if (choice == UPDATE_FAILED_BEFORE) {
                    ESP_LOGW(TAG, "version %s did not start last time, waiting for the next one", ver);
                    strlcpy(s_ota_msg, "update did not start, went back", sizeof(s_ota_msg));
                } else if (choice == UPDATE_LOAD) {
                    ESP_LOGI(TAG, "new version %s (running: %s)", ver, box_version());
                    do_update(ver);
                } else {
                    strlcpy(s_ota_msg, "up to date", sizeof(s_ota_msg));
                }
            } else {
                reached = false;
                strlcpy(s_ota_msg, "server not reachable", sizeof(s_ota_msg));
            }
        }
        if (esp_timer_get_time() > 10LL * 60 * 1000000) mark_valid("ran for 10 min");
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(update_look_again_s(reached) * 1000));
    }
}

// ------------------------------------------------------------------ Webserver

static bool authorized(httpd_req_t *req)
{
    char hdr[160] = {0};
    const char *token = cfg_server_home()->token;
    if (token[0] && httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) == ESP_OK &&
        strncmp(hdr, "Bearer ", 7) == 0 && setup_equal(hdr + 7, token))
        return true;
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_sendstr(req, "unauthorized\n");
    return false;
}

static esp_err_t h_info(httpd_req_t *req)
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    char out[640], wg[48];
    box_wg_status(wg, sizeof(wg));
    snprintf(out, sizeof(out),
             "{\"version\":\"%s\",\"partition\":\"%s\",\"ip\":\"%s\",\"uptime_s\":%lld,"
             "\"free_internal\":%u,\"free_psram\":%u,\"ota\":\"%s\",\"ota_percent\":%d,"
             "\"reset\":\"%s\",\"wireguard\":\"%s\",\"wg_on\":%s,\"wg_diag\":\"%s\"}\n",
             box_version(), p ? p->label : "?", s_ip, esp_timer_get_time() / 1000000,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             s_ota_msg, s_ota_percent, reset_reason(), wg, box_wg_enabled() ? "true" : "false", s_wg_diag);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, out);
}

static esp_err_t h_log(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char *copy = heap_caps_malloc(BOX_LOG_SIZE, MALLOC_CAP_SPIRAM);
    if (!copy) return httpd_resp_send_500(req);
    uint64_t from = 0;
    const size_t len = box_log_read_since(&from, copy, BOX_LOG_SIZE);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    esp_err_t r = httpd_resp_send(req, copy, len);
    free(copy);
    return r;
}

static esp_err_t h_lastlog(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    const char *crash = box_crash_report();
    if (crash) httpd_resp_send_chunk(req, crash, HTTPD_RESP_USE_STRLEN);
    size_t prev_len;
    const char *prev = box_log_previous(&prev_len);
    if (prev) {
        httpd_resp_send_chunk(req, "\n--- log of the last run ---\n", HTTPD_RESP_USE_STRLEN);
        httpd_resp_send_chunk(req, prev, prev_len);
    } else {
        httpd_resp_send_chunk(req, "no log of the last run\n", HTTPD_RESP_USE_STRLEN);
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t h_ota(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    s_ota_asked = true;
    if (s_ota_task) xTaskNotifyGive(s_ota_task);
    return httpd_resp_sendstr(req, "ok, looking for an update\n");
}

static esp_err_t h_reboot(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    httpd_resp_sendstr(req, "restarting\n");
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return ESP_OK;
}

static bool web_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;          // box_setup.c also tests the connection to the server in it
    cfg.max_uri_handlers = 10;
    cfg.max_open_sockets = 4;       // phones open many at once, the box has only 10 in total
    cfg.lru_purge_enable = true;
    httpd_handle_t srv;
    const esp_err_t up = httpd_start(&srv, &cfg);
    ESP_LOGI(TAG, "internal memory: %u free, largest piece %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    if (up != ESP_OK) {
        ESP_LOGW(TAG, "web server does not start: %s", esp_err_to_name(up));
        return false;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/info", .method = HTTP_GET, .handler = h_info},
        {.uri = "/log", .method = HTTP_GET, .handler = h_log},
        {.uri = "/lastlog", .method = HTTP_GET, .handler = h_lastlog},
        {.uri = "/ota", .method = HTTP_POST, .handler = h_ota},
        {.uri = "/reboot", .method = HTTP_POST, .handler = h_reboot},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) httpd_register_uri_handler(srv, &uris[i]);
    box_setup_register(srv);
    return true;
}

void box_service_start(void)
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    ESP_LOGI(TAG, "Kiste version %s from partition %s, reset reason: %s", box_version(),
             p ? p->label : "?", reset_reason());
    const char *crash = box_crash_report();
    if (crash) ESP_LOGE(TAG, "%s", crash);
    box_sdlog_start();   // log also to the microSD
    s_net = xEventGroupCreate();
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_ip, NULL);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_ip, NULL);
    // In case the Wi-Fi was up before we signed up for its events
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && ip.ip.addr) {
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ip.ip));
        xEventGroupSetBits(s_net, BIT_GOT_IP);
    }
    // Stack in internal RAM: while flash is written, the cache (and so PSRAM) is off for a moment
    if (xTaskCreate(ota_task, "box_ota", 8192, NULL, 3, &s_ota_task) != pdPASS)
        ESP_LOGE(TAG, "no memory for updates and the web server");
    // WireGuard: X25519 needs space, so 8 KB. In PSRAM, the task does not touch the flash: after deep sleep there was often no piece
    // of internal memory left that is large enough, and then no tunnel until the next start
    if (!cfg_wg()) wg_msg(N_("not set up"));
    else if (xTaskCreatePinnedToCoreWithCaps(wg_task, "box_wg", 8192, NULL, 3, &s_wg_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM) != pdPASS)
        ESP_LOGE(TAG, "no memory for WireGuard");
}
