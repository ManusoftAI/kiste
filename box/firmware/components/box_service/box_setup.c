#include "box_setup.h"

#include <stdio.h>
#include <string.h>
#include "box_config.h"
#include "setup_api.h"
#include "box_service.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

static const char *TAG = "setup";
extern const char page_start[] asm("_binary_setup_html_start");

void box_wifi_setup_hold(bool on);                    // system_status.cpp
int box_wifi_scan_names(char (*out)[33], int max);
void box_wifi_reconnect(void);

#define IDLE_S (10 * 60)
#define SCAN_MAX 20

static SemaphoreHandle_t s_lock;       // guards everything below
static setup_info_t s_info;
static int64_t s_last_us;
static int s_wrong;
static char s_seen[SCAN_MAX][33];
static int s_seen_n;
static bool s_ap_up;                   // only the setup task
static volatile bool s_want, s_want_ap;
static TaskHandle_t s_task;
static esp_netif_t *s_ap;

static void take(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void give(void) { xSemaphoreGive(s_lock); }

static void set_mode(setup_mode_t m)
{
    take();
    s_info.mode = m;
    give();
}

static bool sta_ip(char *out, uint32_t *raw)
{
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip = {0};
    if (!sta || esp_netif_get_ip_info(sta, &ip) != ESP_OK || !ip.ip.addr) return false;
    if (out) snprintf(out, 16, IPSTR, IP2STR(&ip.ip));
    if (raw) *raw = ip.ip.addr;
    return true;
}

static void random_text(char *out, int n, const char *from)
{
    const uint32_t k = strlen(from);
    for (int i = 0; i < n; i++) {
        uint32_t r;
        do r = esp_random(); while (r >= UINT32_MAX - UINT32_MAX % k);   // no letter more likely than another
        out[i] = from[r % k];
    }
    out[n] = 0;
}

// ------------------------------------------------------------------ own Wi-Fi

static bool ap_up(void)
{
    if (!s_ap) s_ap = esp_netif_create_default_wifi_ap();
    if (!s_ap) return false;
    wifi_config_t c = {0};
    take();
    strlcpy((char *)c.ap.ssid, s_info.ssid, sizeof(c.ap.ssid));
    strlcpy((char *)c.ap.password, s_info.pwd, sizeof(c.ap.password));
    give();
    c.ap.ssid_len = strlen((char *)c.ap.ssid);
    c.ap.authmode = WIFI_AUTH_WPA2_PSK;
    c.ap.max_connection = 2;
    c.ap.channel = 1;   // follows the other network if the box is connected to one
    esp_wifi_set_storage(WIFI_STORAGE_RAM);   // must be gone after a restart
    const bool ok = esp_wifi_set_mode(WIFI_MODE_APSTA) == ESP_OK && esp_wifi_set_config(WIFI_IF_AP, &c) == ESP_OK;
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);
    s_ap_up = true;
    return ok;
}

static void ap_down(void)
{
    if (!s_ap_up) return;
    s_ap_up = false;
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);
}

static int dns_open(void)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(53)};
    a.sin_addr.s_addr = inet_addr("192.168.4.1");   // not in the other network
    if (fd >= 0 && bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

// Every name leads to the box, so the phone opens the page by itself. Waits up to 200 ms.
static void dns_serve(int fd)
{
    static const unsigned char ip[4] = {192, 168, 4, 1};
    fd_set r;
    FD_ZERO(&r);
    FD_SET(fd, &r);
    struct timeval tv = {.tv_usec = 200000};
    if (select(fd + 1, &r, NULL, NULL, &tv) <= 0) return;
    unsigned char pkt[300];
    struct sockaddr_in from;
    socklen_t fl = sizeof(from);
    const int n = recvfrom(fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &fl);
    const int len = n > 0 ? setup_dns_reply(pkt, n, sizeof(pkt), ip) : 0;
    if (len) sendto(fd, pkt, len, 0, (struct sockaddr *)&from, fl);
}

// ------------------------------------------------------------------ requests, from the page or over USB

static cJSON *state(void)
{
    cJSON *o = setup_state();
    cJSON *seen = cJSON_AddArrayToObject(o, "seen");
    take();
    for (int i = 0; i < s_seen_n; i++) cJSON_AddItemToArray(seen, cJSON_CreateString(s_seen[i]));
    give();
    cJSON_AddBoolToObject(o, "online", sta_ip(NULL, NULL));
    cJSON_AddStringToObject(o, "version", box_version());
    return o;
}

static const char *test_server(const cJSON *body);

static cJSON *change(const cJSON *body)
{
    const cJSON *op = cJSON_GetObjectItemCaseSensitive(body, "op");
    const char *error;
    if (cJSON_IsString(op) && strcmp(op->valuestring, "server_test") == 0) {
        error = test_server(body);
    } else if (cJSON_IsString(op) && strcmp(op->valuestring, "finish") == 0) {
        error = NULL;
        set_mode(SETUP_DONE);
    } else {
        error = setup_change(body);
    }
    ESP_LOGI(TAG, "%s: %s", cJSON_IsString(op) ? op->valuestring : "?", error ? error : "ok");
    cJSON *o = cJSON_CreateObject();
    if (error) cJSON_AddStringToObject(o, "error", error);
    else cJSON_AddBoolToObject(o, "ok", true);
    return o;
}

// Whoever has the cable has the box, so no code is asked for. But only while the display shows the setup.
static setup_usb_t *s_usb;

static void usb_open(void)
{
    usb_serial_jtag_driver_config_t c = {.tx_buffer_size = 1024, .rx_buffer_size = 1024};
    if (usb_serial_jtag_is_driver_installed() || usb_serial_jtag_driver_install(&c) != ESP_OK) return;
    s_usb = calloc(1, sizeof(*s_usb));
    if (!s_usb) usb_serial_jtag_driver_uninstall();
}

static void usb_close(void)
{
    if (!s_usb) return;
    memset(s_usb, 0, sizeof(*s_usb));   // held token and password
    free(s_usb);
    s_usb = NULL;
    usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(300));
    usb_serial_jtag_driver_uninstall();
}

static void usb_send(const char *s)
{
    for (size_t n = strlen(s); n;) {
        const int k = usb_serial_jtag_write_bytes(s, n < 512 ? n : 512, pdMS_TO_TICKS(300));
        if (k <= 0) return;   // nobody is listening
        s += k;
        n -= k;
    }
}

static void usb_serve(void)
{
    char in[128];
    int n;
    while (s_usb && (n = usb_serial_jtag_read_bytes(in, sizeof(in), 0)) > 0) {
        for (int i = 0; i < n; i++) {
            char *json = setup_usb_byte(s_usb, in[i]);
            if (!json) continue;
            cJSON *body = cJSON_Parse(json);
            memset(json, 0, strlen(json));
            take();
            s_last_us = esp_timer_get_time();
            give();
            const char *op = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body, "op"));
            cJSON *answer = op && strcmp(op, "state") == 0 ? state() : change(body);
            char *text = cJSON_PrintUnformatted(answer);
            if (text) {
                usb_send("\nKISTE ");
                usb_send(text);
                usb_send("\n");
            }
            cJSON_free(text);
            cJSON_Delete(answer);
            cJSON_Delete(body);
        }
    }
}

// ------------------------------------------------------------------ setup task

static void (*s_closed_cb)(void);

static void setup_task(void *arg)
{
    int dns = -1;
    bool scanned = false, up = false, up_ap = false;
    usb_open();
    while (s_want) {
        if (!up || up_ap != s_want_ap) {
            const bool ap = s_want_ap;
            if (dns >= 0) close(dns);
            dns = -1;
            set_mode(SETUP_STARTING);
            if (!scanned) {
                char (*names)[33] = calloc(SCAN_MAX, 33);
                const int n = names ? box_wifi_scan_names(names, SCAN_MAX) : 0;
                take();
                if (n) memcpy(s_seen, names, SCAN_MAX * 33);
                s_seen_n = n;
                give();
                free(names);
                scanned = true;
                if (!s_want) break;
            }
            bool ok;
            if (ap) {
                box_wifi_setup_hold(true);
                ok = ap_up();
                if (ok) dns = dns_open();
            } else {
                ap_down();
                box_wifi_setup_hold(false);
                ok = sta_ip(NULL, NULL);
            }
            up = true;
            up_ap = ap;
            take();
            s_last_us = esp_timer_get_time();
            give();
            set_mode(!ok ? SETUP_FAILED : ap ? SETUP_AP : SETUP_LAN);
            ESP_LOGI(TAG, "setup %s: %s", ap ? "over the own Wi-Fi" : "in the current network", ok ? "open" : "failed");
        }
        wifi_sta_list_t list = {0};
        const bool joined = up_ap && esp_wifi_ap_get_sta_list(&list) == ESP_OK && list.num > 0;
        char ip[16] = "";
        sta_ip(ip, NULL);
        take();
        s_info.joined = joined;
        strcpy(s_info.ip, ip);
        s_info.left_s = IDLE_S - (int)((esp_timer_get_time() - s_last_us) / 1000000);
        if (s_info.left_s <= 0 || s_wrong >= SETUP_MAX_WRONG) s_want = false;
        const bool done = s_info.mode == SETUP_DONE;
        give();
        if (done) {
            vTaskDelay(pdMS_TO_TICKS(1500));   // the page still gets its answer
            break;
        }
        usb_serve();
        if (dns >= 0) dns_serve(dns);
        else vTaskDelay(pdMS_TO_TICKS(200));
    }
    usb_close();
    if (dns >= 0) close(dns);
    ap_down();
    box_wifi_setup_hold(false);
    const bool restart = cfg_restart_needed();
    ESP_LOGI(TAG, "setup closed%s", restart ? ", restart" : "");
    if (restart) {
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
    if (s_closed_cb) s_closed_cb();
    box_wifi_reconnect();
    take();
    memset(&s_info, 0, sizeof(s_info));
    s_want = false;
    s_task = NULL;
    give();
    vTaskDelete(NULL);
}

#define SETUP_MARK "KISTE SETUP\n"   // kiste/usb.py writes it into the partition nobody uses

bool box_setup_requested(void)
{
    char mark[sizeof(SETUP_MARK) - 1];
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "model");
    if (!p || esp_partition_read(p, 0, mark, sizeof(mark)) != ESP_OK || memcmp(mark, SETUP_MARK, sizeof(mark)) != 0) return false;
    return esp_partition_erase_range(p, 0, p->erase_size) == ESP_OK;   // if it stays, the setup would come at every start
}

bool box_setup_start(bool own_wifi)
{
    if (!s_lock) return false;
    take();
    s_want_ap = own_wifi;
    s_last_us = esp_timer_get_time();
    if (!s_task) {
        memset(&s_info, 0, sizeof(s_info));
        s_info.mode = SETUP_STARTING;
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
        snprintf(s_info.ssid, sizeof(s_info.ssid), "Kiste-%02X%02X", mac[4], mac[5]);
        random_text(s_info.pwd, 10, "abcdefghjkmnpqrstuvwxyz23456789");   // nothing that looks alike
        random_text(s_info.code, 6, "0123456789");
        s_wrong = 0;
        s_want = true;
        // internal RAM: writes to the flash
        if (xTaskCreate(setup_task, "box_setup", 6144, NULL, 4, &s_task) != pdPASS) {
            s_task = NULL;
            s_info.mode = SETUP_FAILED;
        }
    }
    give();
    return true;
}

void box_setup_set_closed_cb(void (*cb)(void)) { s_closed_cb = cb; }

void box_setup_stop(void) { s_want = false; }

bool box_setup_active(void) { return s_task != NULL; }

void box_setup_get(setup_info_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!s_lock) return;
    take();
    *out = s_info;
    give();
}

// ------------------------------------------------------------------ web pages

// In the own Wi-Fi the password was the check. The peer counts, not the address it called: a device in the other
// network could reach 192.168.4.1 as well, but never receive an answer under an address of the own Wi-Fi.
static bool from_own_wifi(httpd_req_t *req)
{
    struct sockaddr_storage peer;
    socklen_t n = sizeof(peer);
    if (getpeername(httpd_req_to_sockfd(req), (struct sockaddr *)&peer, &n) != 0) return false;
    uint32_t ip = 0, sta = 0;
    if (peer.ss_family == AF_INET) ip = ((struct sockaddr_in *)&peer)->sin_addr.s_addr;
#if CONFIG_LWIP_IPV6
    else if (peer.ss_family == AF_INET6) memcpy(&ip, &((struct sockaddr_in6 *)&peer)->sin6_addr.s6_addr[12], 4);
#endif
    sta_ip(NULL, &sta);
    return setup_own_wifi(ip, sta);
}

typedef enum { ALLOWED, ASK, CLOSED } access_t;
static access_t access_of(httpd_req_t *req)
{
    char code[16] = "";
    const bool sent = httpd_req_get_hdr_value_str(req, "X-Kiste", code, sizeof(code)) == ESP_OK;
    take();
    access_t r = CLOSED;
    if (s_want && (s_info.mode == SETUP_AP || s_info.mode == SETUP_LAN)) {
        const bool own = s_info.mode == SETUP_AP && from_own_wifi(req);
        r = setup_let_in(sent ? code : NULL, s_info.code, own, &s_wrong) ? ALLOWED : ASK;
        if (r == ALLOWED) s_last_us = esp_timer_get_time();
    }
    give();
    return r;
}

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t r = text ? httpd_resp_sendstr(req, text) : httpd_resp_send_500(req);
    cJSON_free(text);
    return r;
}

static esp_err_t send_error(httpd_req_t *req, const char *code)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "error", code);
    return send_json(req, o);
}

static bool allowed(httpd_req_t *req)
{
    const access_t a = access_of(req);
    if (a == ALLOWED) return true;
    httpd_resp_set_status(req, "403 Forbidden");
    send_error(req, a == ASK ? "code" : "closed");
    return false;
}

static esp_err_t h_page(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    return httpd_resp_sendstr(req, page_start);
}

static esp_err_t h_state(httpd_req_t *req)
{
    return allowed(req) ? send_json(req, state()) : ESP_OK;
}

// NULL = the server answers and accepts the token
static const char *test_server(const cJSON *body)
{
    char url[128], token[129], auth[140];
    const char *bad = setup_server_from(body, url, 81, token, sizeof(token));
    if (bad) return bad;
    if (!sta_ip(NULL, NULL)) return "offline";
    strlcat(url, "/api/jobs?limit=1&brief=1", sizeof(url));
    snprintf(auth, sizeof(auth), "Bearer %s", token);
    esp_http_client_config_t cfg = {.url = url, .timeout_ms = 5000, .disable_auto_redirect = true};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return "unreachable";
    esp_http_client_set_header(c, "Authorization", auth);
    const esp_err_t r = esp_http_client_perform(c);
    const int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    if (r != ESP_OK) return "unreachable";
    return status == 200 ? NULL : status == 401 || status == 403 ? "refused" : "other";
}

static esp_err_t h_change(httpd_req_t *req)
{
    if (!allowed(req)) return ESP_OK;
    if (req->content_len == 0 || req->content_len > 6000) return send_error(req, "request");
    char *text = malloc(req->content_len + 1);
    if (!text) return httpd_resp_send_500(req);
    size_t got = 0;
    while (got < req->content_len) {
        const int n = httpd_req_recv(req, text + got, req->content_len - got);
        if (n <= 0) {
            free(text);
            return ESP_FAIL;
        }
        got += n;
    }
    text[got] = 0;
    cJSON *body = cJSON_Parse(text);
    memset(text, 0, got);
    free(text);
    cJSON *answer = change(body);
    cJSON_Delete(body);
    return send_json(req, answer);
}

// Phones ask some address of their maker whether there is internet; sent here, they open the page
static esp_err_t h_missing(httpd_req_t *req, httpd_err_code_t err)
{
    take();
    const bool ap = s_info.mode == SETUP_AP;
    give();
    if (!ap || !from_own_wifi(req)) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, NULL);
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/setup");
    return httpd_resp_sendstr(req, "setup");   // iOS wants some content
}

void box_setup_register(void *httpd)
{
    s_lock = xSemaphoreCreateMutex();
    const httpd_uri_t uris[] = {
        {.uri = "/setup", .method = HTTP_GET, .handler = h_page},
        {.uri = "/api/setup", .method = HTTP_GET, .handler = h_state},
        {.uri = "/api/setup", .method = HTTP_POST, .handler = h_change},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) httpd_register_uri_handler(httpd, &uris[i]);
    httpd_register_err_handler(httpd, HTTPD_404_NOT_FOUND, h_missing);
}
