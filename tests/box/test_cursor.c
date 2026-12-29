// The computer a dictation goes to: what is shown, and choosing another one (cursor_target.c)
#include <setjmp.h>
#include "idf_stub.h"
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
#include "../../box/firmware/components/VoiceApp/cursor_target.c"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

static int64_t s_us = 1000000;
static int s_cfg_server = 1, s_status = 200;
static bool s_busy, s_online = true;
static const char *s_body = "";
static char s_asked[240];                 // address of the last request
static int s_method, s_requests, s_given;
static void (*s_meanwhile)(void);         // while the request is on its way
static jmp_buf s_end;

int64_t esp_timer_get_time(void) { return s_us; }
void sim_log(char l, const char *t, const char *f, ...) {}
int sim_task_create(void (*fn)(void *), const char *name, TaskHandle_t *out) { *out = (void *)1; return pdPASS; }
void sim_notify(TaskHandle_t t) { s_given++; }
uint32_t sim_notify_take(void) { longjmp(s_end, 1); }   // one round of the task
int cfg_server_id(void) { return s_cfg_server; }
const char *box_server_url(void) { return "http://s"; }
const char *box_token(void) { return "t"; }
const char *box_device(void) { return "box"; }
bool ve_in_use(void) { return s_busy; }
bool ve_online(void) { return s_online; }
box_screen_t box_power_screen(void) { return BOX_SCREEN_ON; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) { snprintf(s_asked, sizeof(s_asked), "%s", c->url); s_method = c->method; s_requests++; return (void *)1; }
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v) { return ESP_OK; }
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len) { if (s_meanwhile) s_meanwhile(); s_meanwhile = NULL; return s_status ? ESP_OK : ESP_FAIL; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return 0; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return s_status; }
int esp_http_client_read_response(esp_http_client_handle_t c, char *b, int n) { const int k = strlen(s_body) < n ? strlen(s_body) : n; memcpy(b, s_body, k); return k; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { return ESP_OK; }

static void round_(void) { if (!setjmp(s_end)) task(NULL); }
static ct_target_t now(void) { ct_target_t t; ct_target(&t); return t; }
static bool shows(const char *name, bool chosen, bool there, bool several)
{
    const ct_target_t t = now();
    const bool ok = !strcmp(t.name, name) && t.chosen == chosen && t.there == there && t.several == several;
    if (!ok) printf("  \"%s\" chosen %d there %d several %d\n", t.name, t.chosen, t.there, t.several);
    return ok;
}
static void start(const char *body)
{
    s_us += 10 * SHOWN_US;
    s_body = body; s_status = 200; s_busy = false; s_online = true;
    now();
    round_();
}
#define BOTH "\"names\": [\"Mac\", \"Windows\"]"
#define AUTO "{\"name\": \"Mac\", " BOTH ", \"chosen\": false, \"there\": true}"
static void choose_mac(void) { ct_choose("Mac"); }
static void shown_often(void) { for (int i = 0; i < 5; i++) now(); }

int main(void)
{
    // The display asks all the time, also while the first answer is on its way
    s_body = AUTO;
    now();
    s_meanwhile = shown_often;
    round_();
    CHECK(shows("Mac", false, true, true) && s_method == HTTP_METHOD_GET && !strcmp(s_asked, "http://s/api/box/cursor?device=box"));

    // An older server knows only the name, and with one computer there is nothing to choose
    start("{\"name\": \"Mac\"}");
    CHECK(shows("Mac", false, true, false));
    ct_choose("Mac");
    CHECK(shows("Mac", false, true, false) && !s_wished);
    start("{\"name\": \"\", \"names\": [], \"chosen\": false, \"there\": false}");
    CHECK(shows("", false, false, false));

    // Chosen: shown at once, told to the server even while somebody already talks
    start(AUTO);
    CHECK(now().n == 2 && !strcmp(now().names[1], "Windows"));
    ct_choose("Windows");
    CHECK(shows("Windows", true, true, true));
    s_busy = true;
    s_body = "{\"name\": \"Windows\", " BOTH ", \"chosen\": true, \"there\": true}";
    round_();
    CHECK(s_method == HTTP_METHOD_POST && !strcmp(s_asked, "http://s/api/box/cursor?device=box&to=Windows") && !s_wished);
    const int before = s_requests;
    round_();
    CHECK(s_requests == before);   // now the network belongs to the voice
    s_busy = false;
    ct_choose("Gone");
    CHECK(shows("Windows", true, true, true) && !s_wished);   // it went while the choice was open
    ct_choose("");
    CHECK(shows("", false, false, true));   // the one used last: which one that is, the server says
    s_body = AUTO;
    round_();
    CHECK(!strcmp(s_asked, "http://s/api/box/cursor?device=box&to=") && shows("Mac", false, true, true));

    // Chosen while an answer is on its way: that one is old
    s_meanwhile = choose_mac;
    round_();
    CHECK(shows("Mac", true, true, true) && s_wished);
    s_body = "{\"name\": \"Mac\", " BOTH ", \"chosen\": true, \"there\": true}";
    round_();
    CHECK(!strcmp(s_asked, "http://s/api/box/cursor?device=box&to=Mac") && !s_wished);

    // Not told: never show a choice that the server does not know
    ct_choose("Windows");
    s_status = 0;
    round_();
    CHECK(shows("", false, false, false) && !s_wished);

    // The chosen one is gone: not a name for the voice app, and there is a way back
    start("{\"name\": \"Windows\", \"names\": [\"Mac\"], \"chosen\": true, \"there\": false}");
    char name[24];
    CHECK(shows("Windows", true, false, true) && !ct_name(name, sizeof(name)) && !name[0]);
    ct_choose("");
    CHECK(shows("", false, false, true));

    // Another server: neither its name nor the choice counts there
    start(AUTO);
    ct_choose("Mac");
    s_cfg_server = 2;
    CHECK(shows("", false, false, false) && !s_wished);
    round_();
    CHECK(s_method == HTTP_METHOD_GET && shows("Mac", false, true, true));

    start("{\"name\": \"Mac\", \"names\": [\"M");   // cut off
    CHECK(shows("", false, false, false));
    start("{\"name\": \"A\", \"names\": [\"A\", \"B\", \"C\", \"D\", \"E\", \"F\", \"G\", 7, \"0123456789012345678901234567890\"]}");
    CHECK(s_seen.n == CT_NAMES);
    puts(s_fail ? "cursor: FAILED" : "cursor: ok");
    return s_fail != 0;
}
