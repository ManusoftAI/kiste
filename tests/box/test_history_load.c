// Getting earlier conversations and dictations (history_load.c): what the display is given, whatever the server says
#include "idf_stub.h"
#include "steps.h"
#ifndef HTTP_METHOD_DELETE
#define HTTP_METHOD_DELETE 4
#endif
#include "../../box/firmware/components/HistoryApp/history_load.c"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

static int s_status = 200, s_method, s_ms, s_requests;
static bool s_talking, s_dark, s_cut, s_no_client;
static const char *s_body = "";
static char s_asked[256];
static void (*s_meanwhile)(void);         // while the request is on its way
static steps_t s_steps;

int64_t esp_timer_get_time(void) { return 0; }
void sim_log(char l, const char *t, const char *f, ...) {}
int sim_task_create(void (*fn)(void *), const char *name, TaskHandle_t *out) { *out = (void *)1; return pdPASS; }
void sim_notify(TaskHandle_t t) {}
uint32_t sim_notify_take(void) { steps_pause(&s_steps); return 1; }
const char *box_server_url(void) { return "http://s"; }
const char *box_token(void) { return "t"; }
const char *box_device(void) { return "box"; }
bool ve_recording(void) { return s_talking; }
box_screen_t box_power_screen(void) { return s_dark ? BOX_SCREEN_OFF : BOX_SCREEN_ON; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{
    snprintf(s_asked, sizeof(s_asked), "%s", c->url + strlen("http://s"));
    s_method = c->method;
    s_ms = c->timeout_ms;
    s_requests++;
    return s_no_client ? NULL : (void *)1;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v) { return ESP_OK; }
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len) { if (s_meanwhile) s_meanwhile(); s_meanwhile = NULL; return s_status ? ESP_OK : ESP_FAIL; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return 0; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return s_status; }
int esp_http_client_read_response(esp_http_client_handle_t c, char *b, int n) { const int k = (int)strlen(s_body) < n ? (int)strlen(s_body) : n; memcpy(b, s_body, (size_t)k); return k; }
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return !s_cut; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { return ESP_OK; }

static hl_info_t s_i;
static hp_item_t s_items[HP_ITEMS];
static hp_turn_t s_turns[HP_TURNS];
static char s_text[HL_WHOLE];

static void answer(int status, const char *body) { s_status = status; s_body = body; steps_go(&s_steps, task); }   // one round of the task
static bool asked(int method, const char *path)
{
    if (s_method == method && !strcmp(s_asked, path)) return true;
    printf("  asked %d %s\n", s_method, s_asked);
    return false;
}
static hl_state_t list(void) { hl_items(0, &s_i, s_items); return s_i.state; }
static hl_state_t page(void) { hl_page(0, &s_i, s_turns, s_text); return s_i.state; }
static void other_list(void) { hl_list(HL_TEXTS); }
static void closed(void) { hl_stop(); }

#define TALKS "{\"conversations\": [{\"id\": \"a\", \"t\": 5, \"n\": 2, \"title\": \"Roof\"}, {\"id\": \"b\", \"t\": 4, \"n\": 1, \"title\": \"Moon\"}]}"
#define TURNS "{\"turns\": [{\"question\": \"q\", \"answer\": \"a\", \"job\": \"j1\"}]}"

int main(void)
{
    // Before it was started nothing happens, and nothing crashes
    hl_list(HL_TALKS);
    CHECK(hl_items(7, &s_i, s_items) == 7 && hl_page(7, &s_i, s_turns, s_text) == 7 && hl_done() == 0);
    CHECK(hl_start() && hl_start());
    answer(200, TALKS);
    CHECK(s_requests == 0);   // nobody looks at it yet

    // The three lists
    hl_list(HL_TALKS);
    CHECK(list() == HL_LOADING);
    answer(200, TALKS);
    CHECK(asked(HTTP_METHOD_GET, "/api/conversations?limit=30") && s_ms == 5000);
    CHECK(list() == HL_READY && s_i.n == 2 && !strcmp(s_items[1].text, "Moon"));
    hl_list(HL_KIDS);
    CHECK(list() == HL_LOADING && s_i.n == 0);
    answer(409, "{}");
    CHECK(asked(HTTP_METHOD_GET, "/api/kids/conversations?limit=30") && list() == HL_NO_KIDS);
    hl_list(HL_TEXTS);
    answer(200, "{\"days\": 7, \"dictations\": [{\"id\": \"d\", \"t\": 9, \"text\": \"Milk\"}]}");
    CHECK(asked(HTTP_METHOD_GET, "/api/dictations?limit=30&chars=200") && list() == HL_READY && s_i.n == 1 && s_i.days == 7);

    // The display only copies what is new, and what was there stays while nobody answers
    hl_list(HL_TALKS);
    answer(200, TALKS);
    const unsigned v = hl_items(0, &s_i, s_items);
    answer(200, TALKS);
    CHECK(hl_items(v, &s_i, s_items) == v);
    answer(0, "");
    CHECK(hl_items(v, &s_i, s_items) == v && list() == HL_READY);
    s_cut = true;   // half a list
    answer(200, "{\"conversations\": []}");
    s_cut = false;
    CHECK(hl_items(v, &s_i, s_items) == v);
    s_no_client = true;
    answer(200, "{\"conversations\": []}");
    s_no_client = false;
    CHECK(hl_items(v, &s_i, s_items) == v);
    answer(200, "{\"conversations\": []}");
    CHECK(hl_items(v, &s_i, s_items) != v && list() == HL_READY && s_i.n == 0);

    // A server that is away, too old, or says something else
    hl_list(HL_TALKS);
    answer(0, "");
    CHECK(list() == HL_OFFLINE);
    answer(500, "");
    CHECK(list() == HL_OFFLINE);
    answer(404, "");
    CHECK(list() == HL_OLD);
    answer(405, "");
    CHECK(list() == HL_OLD);
    answer(200, "oops");
    CHECK(list() == HL_OLD && s_i.n == 0);

    // Another list was chosen, or it was closed, while the answer was on its way
    hl_list(HL_TALKS);
    s_meanwhile = other_list;
    answer(200, TALKS);
    CHECK(list() == HL_LOADING && s_i.n == 0);
    hl_list(HL_TALKS);
    s_meanwhile = closed;
    answer(200, TALKS);
    CHECK(list() == HL_LOADING);
    const int before = s_requests;
    answer(200, TALKS);
    CHECK(s_requests == before);

    // One conversation: asked for once, and again when somebody looks
    hl_list(HL_TALKS);
    hl_open("a");
    CHECK(page() == HL_LOADING);
    answer(200, TURNS);
    CHECK(asked(HTTP_METHOD_GET, "/api/conversations/a?last=12&chars=1500"));
    CHECK(page() == HL_READY && s_i.n == 1 && !strcmp(s_turns[0].job, "j1"));
    const unsigned p = hl_page(0, &s_i, s_turns, s_text);
    const int once = s_requests;
    answer(200, TURNS);
    CHECK(s_requests == once);
    hl_look();
    answer(200, TURNS);
    CHECK(s_requests == once + 1 && hl_page(p, &s_i, s_turns, s_text) == p);
    hl_look();
    answer(0, "");
    CHECK(hl_page(p, &s_i, s_turns, s_text) == p);
    hl_look();
    answer(200, "{\"turns\": [{\"question\": \"q\", \"answer\": \"a\"}, {\"question\": \"more\"}]}");
    CHECK(hl_page(p, &s_i, s_turns, s_text) != p && page() == HL_READY && s_i.n == 2);
    hl_open("b");
    answer(404, "");
    CHECK(page() == HL_GONE);
    hl_open("b");
    answer(200, "{}");
    CHECK(page() == HL_OLD && s_i.n == 0);
    hl_open(NULL);   // the list again
    answer(200, TALKS);
    CHECK(asked(HTTP_METHOD_GET, "/api/conversations?limit=30"));

    // Going on with it
    hl_open("a");
    hl_go_on();
    CHECK(hl_done() == 0);
    answer(200, "{}");
    CHECK(asked(HTTP_METHOD_POST, "/api/conversations/a/continue") && hl_done() == 1 && hl_done() == 0);   // told once
    hl_go_on();
    answer(500, "");
    CHECK(hl_done() == -1);
    hl_list(HL_KIDS);
    hl_open("k");
    answer(200, TURNS);
    CHECK(asked(HTTP_METHOD_GET, "/api/kids/conversations/k?last=12&chars=1500"));
    hl_go_on();
    answer(200, "{}");
    CHECK(asked(HTTP_METHOD_POST, "/api/kids/conversations/k/continue") && hl_done() == 1);

    // One dictation: read, written into the computer, deleted
    hl_list(HL_TEXTS);
    hl_open("d");
    answer(200, "{\"text\": \"Milk and bread\"}");
    CHECK(asked(HTTP_METHOD_GET, "/api/dictations/d") && page() == HL_READY && !strcmp(s_text, "Milk and bread"));
    hl_insert();
    answer(200, "{\"inserted\": \"mac\"}");
    CHECK(asked(HTTP_METHOD_POST, "/api/dictations/d/insert?device=box") && s_ms == 12000 && hl_done() == 1);
    hl_insert();
    answer(200, "{\"inserted\": \"\"}");
    CHECK(hl_done() == HL_NOBODY);
    hl_insert();
    answer(0, "");
    CHECK(hl_done() == -1);
    hl_delete();
    answer(200, "{}");
    CHECK(asked(HTTP_METHOD_DELETE, "/api/dictations/d") && hl_done() == 1);
    hl_delete();
    answer(404, "");   // it is gone already
    CHECK(hl_done() == 1);
    hl_delete();
    s_meanwhile = closed;
    answer(200, "{}");
    CHECK(hl_done() == 0);

    // In the dark, and while somebody talks, nothing is asked. A wish does not wait for later
    hl_list(HL_TALKS);
    const int quiet = s_requests;
    s_dark = true;
    answer(200, TALKS);
    s_dark = false;
    s_talking = true;
    answer(200, TALKS);
    CHECK(s_requests == quiet && list() == HL_LOADING);
    hl_open("a");
    hl_go_on();
    answer(200, "{}");
    CHECK(s_requests == quiet && hl_done() == -1);
    s_talking = false;
    answer(200, TURNS);
    CHECK(s_requests == quiet + 1 && page() == HL_READY);

    printf("history, loading: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
