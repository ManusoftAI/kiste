#include "sim.h"
#include <dirent.h>
#include <setjmp.h>
#include <ucontext.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "box_power.h"
#include "box_tune.h"
#include "box_service.h"
#include "box_config.h"
#include "net_probe.h"

sim_t *S;
bool sim_verbose;
static bool s_deepsleep, s_running;
static int64_t s_boot, s_end;
static jmp_buf s_out;
static struct { int64_t at; void (*fn)(void); } s_evs[128];
static int s_evs_n;
static void (*s_engine)(void *), (*s_writer_fn)(void *);

void sim_log(char lvl, const char *tag, const char *fmt, ...)
{
    if (!sim_verbose) return;
    va_list a;
    va_start(a, fmt);
    printf("    %8.2f %c %s: ", (double)S->now / 1e6, lvl, tag);
    vprintf(fmt, a);
    puts("");
    va_end(a);
}
void sim_trace(const char *fmt, ...)
{
    size_t n = strlen(S->trace);
    va_list a;
    va_start(a, fmt);
    vsnprintf(S->trace + n, sizeof(S->trace) - n, fmt, a);
    va_end(a);
    strlcat(S->trace, " ", sizeof(S->trace));
    if (strcmp(S->trace + n, "pling ") == 0 && S->press_at) {
        const int ms = (int)((S->now - S->press_at) / 1000);
        if (ms > S->worst_ms) S->worst_ms = ms;
        S->plings++;
        S->press_at = 0;
    }
    if (sim_verbose) printf("    %8.2f > %s\n", (double)S->now / 1e6, S->trace + n);
}

// ---------------------------------------------------------------- time
int64_t esp_timer_get_time(void) { return S->now - s_boot; }
time_t sim_time(time_t *t) { time_t v = 1798000000 + S->now / 1000000; if (t) *t = v; return v; }
void sim_at(double s, void (*fn)(void))
{
    int i = 0;
    while (i < s_evs_n && s_evs[i].fn) i++;
    if (i == (int)(sizeof(s_evs) / sizeof(s_evs[0]))) abort();
    if (i == s_evs_n) s_evs_n++;
    s_evs[i].at = s_boot + (int64_t)(s * 1e6);
    s_evs[i].fn = fn;
}
// The task that loads the next part of an answer runs next to the engine, whenever that one waits, in the same simulated time
static void (*s_load_fn)(void *);
static ucontext_t s_main_ctx, s_load_ctx;
static bool s_in_load, s_load_started;
static int s_load_notes;
static int64_t s_load_wake;                   // INT64_MAX = until it is notified
static void load_entry(void) { s_load_fn(NULL); }
static void load_run(void)
{
    if (!s_load_started) {
        const size_t size = 1024 * 1024;
        getcontext(&s_load_ctx);
        s_load_ctx.uc_stack.ss_sp = malloc(size);
        s_load_ctx.uc_stack.ss_size = size;
        makecontext(&s_load_ctx, load_entry, 0);
        s_load_started = true;
    }
    s_in_load = true;
    swapcontext(&s_main_ctx, &s_load_ctx);
    s_in_load = false;
}
static void load_sleep(int64_t until) { s_load_wake = until; swapcontext(&s_load_ctx, &s_main_ctx); }
TaskHandle_t sim_current_task(void) { return (TaskHandle_t)(s_in_load ? 2L : 1L); }

void sim_advance(int64_t us)
{
    int64_t to = S->now + us;
    if (s_in_load) { load_sleep(to); return; }
    for (;;) {
        int best = -1;
        for (int i = 0; i < s_evs_n; i++) {
            if (s_evs[i].fn && s_evs[i].at <= to && (best < 0 || s_evs[i].at < s_evs[best].at)) best = i;
        }
        if (s_load_fn && s_load_wake <= to && (best < 0 || s_load_wake < s_evs[best].at)) {
            if (s_load_wake > S->now) S->now = s_load_wake;
            load_run();
            continue;
        }
        if (best < 0) break;
        if (s_evs[best].at > S->now) S->now = s_evs[best].at;
        void (*fn)(void) = s_evs[best].fn;
        s_evs[best].fn = NULL;
        fn();
    }
    S->now = to;
    if (s_running && S->now >= s_end) longjmp(s_out, 1);
}

// ---------------------------------------------------------------- FreeRTOS
EventGroupHandle_t xEventGroupCreate(void) { return calloc(1, sizeof(struct sim_ev)); }
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t b) { return g->bits |= b; }
EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t b) { EventBits_t o = g->bits; g->bits &= ~b; return o; }
EventBits_t xEventGroupGetBits(EventGroupHandle_t g) { return g->bits; }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t b, int clear, int all, TickType_t wait)
{
    int64_t until = S->now + (int64_t)wait * 1000;
    int spins = 0;
    while (!(g->bits & b) && S->now < until) sim_advance(until - S->now > 10000 ? 10000 : until - S->now), spins++;
    if (!spins) sim_advance(1000);   // otherwise an endless loop without waiting would hang
    return g->bits;
}
int sim_task_create(void (*fn)(void *), const char *name, TaskHandle_t *out)
{
    if (strcmp(name, "voice") == 0) s_engine = fn;
    if (strcmp(name, "rq_writer") == 0) s_writer_fn = fn;
    const bool load = strcmp(name, "voice_ahead") == 0;
    if (load) s_load_fn = fn;
    if (out) *out = (TaskHandle_t)(load ? 2L : 1L);
    return pdPASS;
}
// The writing task of the queue runs exactly once with every wake-up
static jmp_buf s_w_out;
static int s_w_turn;
uint32_t sim_notify_take(void)
{
    if (s_in_load) {
        while (!s_load_notes) load_sleep(INT64_MAX);
        s_load_notes = 0;
        return 1;
    }
    if (s_w_turn++) longjmp(s_w_out, 1);
    return 1;
}
void sim_notify(TaskHandle_t t)
{
    if (t == (TaskHandle_t)2L) { s_load_notes++; if (s_load_wake == INT64_MAX) s_load_wake = S->now; return; }
    s_w_turn = 0; if (s_writer_fn && !S->card_hangs && !setjmp(s_w_out)) s_writer_fn(NULL);
}

// ---------------------------------------------------------------- system, NVS (files)
void esp_fill_random(void *b, size_t n) { for (size_t i = 0; i < n; i++) ((uint8_t *)b)[i] = (uint8_t)rand(); }
esp_reset_reason_t esp_reset_reason(void) { return s_deepsleep ? ESP_RST_DEEPSLEEP : ESP_RST_POWERON; }
static char *key(const char *k) { static char p[128]; snprintf(p, sizeof(p), "%s/nvs_%s", S->dir, k); return p; }
esp_err_t nvs_open(const char *ns, int m, nvs_handle_t *h) { *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) {}
esp_err_t nvs_commit(nvs_handle_t h) { return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *len)
{
    FILE *f = fopen(key(k), "r");
    if (!f) return ESP_FAIL;
    *len = fread(v, 1, *len, f);
    fclose(f);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t len)
{
    FILE *f = fopen(key(k), "w");
    fwrite(v, 1, len, f);
    fclose(f);
    return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *len) { return nvs_get_blob(h, k, v, len); }
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { return nvs_set_blob(h, k, v, strlen(v) + 1); }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { size_t n = 1; return nvs_get_blob(h, k, v, &n); }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { return nvs_set_blob(h, k, &v, 1); }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { unlink(key(k)); return ESP_OK; }

// ---------------------------------------------------------------- Wi-Fi, audio, card, other services
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *k) { return (esp_netif_t *)1; }
esp_err_t esp_netif_get_ip_info(esp_netif_t *n, esp_netif_ip_info_t *i) { i->ip.addr = S->wlan && S->now - s_boot > 4500000; return ESP_OK; }
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *a) { return ESP_FAIL; }
// Like the real one: Wi-Fi starts ~4.5 s after the box, with power saving on. Before that the call has no effect.
static int s_ps = WIFI_PS_MIN_MODEM;
int sim_wifi_ps_changes;
int sim_wifi_ps_now(void) { return s_ps; }
void sim_wifi_ps(int type) { if (S->now - s_boot > 4500000) { sim_wifi_ps_changes += type != s_ps; s_ps = type; } }
// server 1 is at home (away only with the tunnel), server 2 is a Mac in the same network
bool box_wg_wanted(void) { return S->tunnel_wanted && S->server == 1; }
bool box_server_path(void) { return !box_wg_wanted() || S->tunnel_up; }
void box_wg_notify(void) {}
bool box_wg_enabled(void) { return S->tunnel_wanted; }
bool box_wg_connected(void) { return S->tunnel_up; }
const char *cfg_lang(void) { return "en"; }
bool cfg_done_sound(void) { return S->done_sound; }
int cfg_tune(int which)
{
#define X(name, def, min, max) def,
    static const int DEF[] = {BOX_TUNES(X)};
#undef X
    return DEF[which];
}
void cfg_screen_times(int *dim, int *dark, int *sleep) { *dim = 20; *dark = 60; *sleep = 120; }
int cfg_server_id(void) { return S->server; }
// Setup: next = the server used then, 0 = nothing changed
int cfg_servers_next_id(void) { return S->next_server; }
bool cfg_servers_apply(void) { if (!S->next_server) return false; S->server = S->next_server; S->next_server = 0; return true; }
void box_setup_set_closed_cb(void (*cb)(void)) { S->setup_closed = cb; }
bool cfg_server_use(int id) { if (id != 1 && id != 2) return false; S->server = id; return true; }
static const cfg_server_t SERVERS[2] = {{"Zuhause", "http://srv", "t"}, {"Mac", "http://mac", "t"}};
const cfg_server_t *cfg_server(void) { return &SERVERS[S->server - 1]; }
const cfg_server_t *cfg_server_at(int i, int *id) { if (i < 0 || i > 1) return NULL; if (id) *id = i + 1; return &SERVERS[i]; }
int cfg_server_place(int id) { return id == 1 ? PLACE_HOME : PLACE_OTHER; }
bool cfg_behind_tunnel(const char *url) { return strcmp(url, SERVERS[0].url) == 0; }
esp_err_t bsp_extra_audio_session_acquire(int o) { return S->audio_taken ? ESP_FAIL : ESP_OK; }
void bsp_extra_audio_session_release(int o) {}
esp_err_t bsp_extra_i2s_read(void *b, size_t n, size_t *got, uint32_t to)
{
    if (S->mic_broken) return ESP_FAIL;
    for (size_t i = 0; i < n / 2; i++) ((int16_t *)b)[i] = (int16_t)(1000 * ((int)(i % 8) - 4));
    if (got) *got = n;
    sim_advance(10000);
    return ESP_OK;
}
esp_err_t bsp_extra_i2s_write(const void *b, size_t n, size_t *d, uint32_t to)
{
    if (S->sound_at && S->now - S->sound_at > S->worst_gap) S->worst_gap = S->now - S->sound_at;
    sim_advance((int64_t)n * 1000000 / (24000 * 4));
    S->sound_at = S->now;
    const int16_t *s = b;
    for (size_t i = 0; i < n / 4; i++, S->frames++) {
        S->steps_back += s[i * 2] < S->last_sample;
        S->last_sample = s[i * 2];
    }
    return ESP_OK;
}
void box_wifi_search_now(void) { S->searches++; }
esp_err_t storage_service_acquire(storage_service_lease_t *l) { return ESP_OK; }
void storage_service_release(storage_service_lease_t *l) {}
bool box_battery_get(int *p, int *m, bool *c) { *p = S->bat; *m = 3600; *c = S->charging; return S->bat > 0; }
box_screen_t box_power_screen(void) { return (box_screen_t)S->screen; }
void box_power_keep_dark(void) {}
bool box_power_wake(void) { const bool off = S->screen == BOX_SCREEN_OFF; S->screen = BOX_SCREEN_ON; return off; }
bool box_power_alone(void) { return S->alone; }
void box_power_somebody(void) { S->alone = false; }
int box_power_charge_ma(void) { return 0; }
const char *box_server_url(void) { return cfg_server()->url; }
const char *box_token(void) { return "t"; }
const char *box_version(void) { return "test"; }
const char *box_device(void) { return "a1b2c3"; }
bool box_ota_busy(void) { return false; }
void box_service_set_ota_start_cb(void (*cb)(void)) {}
void box_service_set_busy_cb(bool (*cb)(void)) {}
void box_service_no_restart(bool on) { S->no_restart = on; }
uint32_t box_boot_id(void) { return 1; }
bool box_sdlog_active(void) { return false; }
size_t box_sdlog_next(uint32_t *b, uint32_t *p, char *o, size_t m) { return 0; }
void box_sdlog_sent(uint32_t b, uint32_t e) {}
size_t box_log_read_since(uint64_t *p, char *o, size_t m)
{
    S->log_reads++;
    size_t n = *p < (uint64_t)S->log_size ? (size_t)S->log_size - *p : 0;
    if (n > m) n = m;
    memset(o, 'x', n);
    *p += n;
    return n;
}

// ---------------------------------------------------------------- falscher Server
struct sim_http {
    char url[320];
    int method, timeout, status;
    int64_t sent, busy;               // request is out; the send buffer is full until
    bool served;
    bool lost;       // the answer got lost, see lose_next
    char *req, *res;
    size_t req_n, res_n, pos, cut, from;   // cut: the connection breaks off here, from: Range
};
static char *long_text(const char *head)   // umlauts, so that cutting in the middle of a character is noticed
{
    char *t = calloc(1, (size_t)S->text_len * 2 + strlen(head) + 2);
    strcpy(t, head);
    for (int i = 0; i < S->text_len; i++) strcat(t + (i ? i * 2 : 0), "ü");
    return t;
}
static void add_text(cJSON *o, const char *k, const char *head)
{
    char *t = long_text(head);
    cJSON_AddStringToObject(o, k, t);
    free(t);
}

static int s_host;                    // the server the request arrives at
static int job_no(const char *id)
{
    if (S->gone) return -1;
    for (int i = 0; i < S->jobs_n; i++) if (S->jobs[i].srv == s_host && strncmp(S->jobs[i].id, id, 36) == 0) return i;
    return -1;
}
static int ready_parts(const sim_job_t *j)
{
    int64_t t = S->now - j->at - j->delay;
    int n = t < 0 ? 0 : 1 + (int)(t / (S->voice_us ? S->voice_us : 500000));
    return n > j->parts ? j->parts : n;
}
static bool job_done(const sim_job_t *j) { return S->now >= j->at + j->delay && ready_parts(j) == j->parts; }   // also without parts of its own
static cJSON *job_json(int i, bool brief)
{
    sim_job_t *j = &S->jobs[i];
    char b[40];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", j->id);
    cJSON_AddStringToObject(o, "created", j->created);
    cJSON_AddStringToObject(o, "source", j->notice ? "notice" : "box");
    if (j->who[0]) cJSON_AddStringToObject(o, "who", j->who); else cJSON_AddNullToObject(o, "who");
    cJSON_AddBoolToObject(o, "done", job_done(j));
    if (S->voice_us) cJSON_AddBoolToObject(o, "readable", job_done(j) || ready_parts(j) >= 2);   // otherwise the server is an older one
    if (j->with_other && job_done(j)) cJSON_AddStringToObject(o, "answered_in", S->jobs[0].id);
    if (brief) return o;
    snprintf(b, sizeof(b), "Question %d", i + 1);
    add_text(o, "transcript", b);
    snprintf(b, sizeof(b), "Answer %d", i + 1);
    if ((job_done(j) || (S->voice_us && ready_parts(j) >= 2)) && j->parts) add_text(o, "answer", b);   // no parts: answered together with another one
    return o;
}
static void reply(esp_http_client_handle_t c, cJSON *o)
{
    c->status = 200;
    c->res = cJSON_PrintUnformatted(o);
    c->res_n = strlen(c->res);
    cJSON_Delete(o);
}
static const char *field(const char *req, const char *name)
{
    char k[60];
    snprintf(k, sizeof(k), "name=\"%s\"\r\n\r\n", name);
    const char *p = strstr(req, k);
    return p ? p + strlen(k) : NULL;
}
static void serve(esp_http_client_handle_t c)
{
    const char *p = c->url + strlen("http://srv");
    s_host = strncmp(c->url, "http://mac", 10) == 0 ? 2 : 1;
    c->status = 404;
    if (strncmp(p, "/health", 7) == 0) {
        cJSON *o = cJSON_CreateObject();   // another server may have more to say here than ours
        char more[301];
        memset(more, '.', 300);
        more[300] = 0;
        cJSON_AddStringToObject(o, "note", more);
        reply(c, o);
    } else if (strncmp(p, "/api/dictate?", 13) == 0) {
        S->saving_uploads += s_ps != WIFI_PS_NONE;
        const char *id = strstr(p, "id=");
        if (S->no_dictation || memcmp(c->req, "RIFF", 4) != 0) return;
        const int64_t give_up = S->now + (int64_t)c->timeout * 1000;
        while (S->now < c->sent + S->dictate_us) {
            if (S->now >= give_up) { c->status = -1; return; }
            sim_advance(50000);
        }
        if (strncmp(S->text_id, id + 3, 36) == 0) S->texts_same++;
        else snprintf(S->text_id, sizeof(S->text_id), "%.36s", id + 3), S->texts++;
        char b[40];
        snprintf(b, sizeof(b), S->say_nothing ? "" : "Text %d", S->texts);
        cJSON *o = cJSON_CreateObject();
        add_text(o, "text", b);
        const bool insert = strstr(p, "&insert=1") != NULL;
        S->inserts += insert;
        if (insert) cJSON_AddStringToObject(o, "inserted", S->computer ? "mac" : "");
        if (S->change) cJSON_AddStringToObject(o, "change", S->change);
        reply(c, o);
    } else if (strncmp(p, "/api/ask", 8) == 0 || strncmp(p, "/api/kids/ask", 13) == 0) {
        const bool kids = p[5] == 'k';
        if (kids && S->kids_status) { c->status = S->kids_status; return; }
        S->saving_uploads += s_ps != WIFI_PS_NONE;
        if (S->ask_status_n > 0) { S->ask_status_n--; c->status = S->ask_status; return; }
        const char *id = field(c->req, "id"), *cut = field(c->req, "interrupted"), *heard = field(c->req, "heard");
        int i = job_no(id);
        if (i < 0) {
            i = S->jobs_n++;
            sim_job_t *j = &S->jobs[i];
            memset(j, 0, sizeof(*j));
            snprintf(j->id, sizeof(j->id), "%.36s", id);
            j->srv = s_host;
            const char *device = field(c->req, "device");
            if (device) snprintf(j->device, sizeof(j->device), "%.*s", (int)strcspn(device, "\r"), device);
            time_t t = sim_time(NULL);
            strftime(j->created, sizeof(j->created), "%Y-%m-%dT%H:%M:%S+00:00", gmtime(&t));
            strlcpy(j->who, kids ? "kids" : S->who, sizeof(j->who));
            j->kids = kids;
            const char *servers = field(c->req, "servers");
            if (servers) snprintf(j->servers, sizeof(j->servers), "%.*s", (int)strcspn(servers, "\r"), servers);
            const char *about = field(c->req, "about");
            if (about) snprintf(j->about, sizeof(j->about), "%.*s", (int)strcspn(about, "\r"), about);
            if (cut) snprintf(j->cut, sizeof(j->cut), "%.36s", cut), j->heard = atoi(heard);
            j->at = S->now;
            j->delay = S->delay;
            j->parts = S->parts;
            if ((j->empty = S->say_nothing)) j->parts = 1, j->delay = 300000;
            S->say_nothing = false;
            j->samples = (int)(c->req_n / 2);
        }
        S->jobs[i].posts++;
        if (S->lose_replies > 0) { S->lose_replies--; c->status = -1; return; }
        reply(c, job_json(i, false));
    } else if (strncmp(p, "/api/box/arrived?", 17) == 0) {
        S->arrived_asked++;
        if (!S->arrived_s || c->method != HTTP_METHOD_POST) return;
        S->arrived_n = 0;
        for (int i = 0; i < S->jobs_n; i++) S->arrived_n += !S->jobs[i].notice && !job_done(&S->jobs[i]);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "recordings", S->arrived_n);
        if (S->arrived_n > 1) {
            sim_job_t *j = &S->jobs[S->jobs_n++];
            memset(j, 0, sizeof(*j));
            snprintf(j->id, sizeof(j->id), "11111111-0000-4000-8000-%012d", S->jobs_n);
            time_t t = sim_time(NULL);
            strftime(j->created, sizeof(j->created), "%Y-%m-%dT%H:%M:%S+00:00", gmtime(&t));
            j->notice = true;
            j->srv = s_host;
            j->parts = 1;
            j->at = S->now;
            cJSON_AddNumberToObject(o, "seconds", S->arrived_s);
            cJSON_AddStringToObject(o, "job", j->id);
        }
        reply(c, o);
    } else if (strncmp(p, "/api/box/log?", 13) == 0) {
        if (S->log_refused > 0) S->log_refused--, c->status = 500;
        else S->log_got += (int)c->req_n, c->status = 200;
    } else if (strncmp(p, "/api/jobs?", 10) == 0) {
        cJSON *a = cJSON_CreateArray();
        const char *device = strstr(p, "device=");
        const char *limit = strstr(p, "limit=");
        const int most = limit ? atoi(limit + 6) : 20;
        for (int i = S->jobs_n > most ? S->jobs_n - most : 0; i < S->jobs_n; i++) {
            const sim_job_t *j = &S->jobs[i];
            if (S->gone || j->srv != s_host || (device && j->device[0] && strcmp(device + 7, j->device) != 0)) continue;
            cJSON_AddItemToArray(a, job_json(i, strstr(p, "brief=1") != NULL));
        }
        reply(c, a);
    } else if (strncmp(p, "/api/jobs/", 10) == 0) {
        int i = job_no(p + 10), n;
        if (i < 0) return;
        if (S->broken == i + 1) { c->status = S->broken_status; return; }
        const char *rest = p + 46;
        sim_job_t *j = &S->jobs[i];
        if (sscanf(rest, "/parts/%d", &n) == 1) {
            if (S->part_status) { c->status = S->part_status; return; }
            uint32_t rate = 24000, bytes = 24000 * 2 * (S->part_s ? S->part_s : 1);   // 1 s of sound
            uint16_t ch = 1, bits = 16;
            c->res = calloc(1, 44 + bytes);
            memcpy(c->res, "RIFF", 4);
            memcpy(c->res + 22, &ch, 2);
            memcpy(c->res + 24, &rate, 4);
            memcpy(c->res + 34, &bits, 2);
            uint32_t fmt = 16;
            memcpy(c->res + 12, "fmt ", 4);
            memcpy(c->res + 16, &fmt, 4);
            memcpy(c->res + 36, "data", 4);
            memcpy(c->res + 40, &bytes, 4);
            c->res_n = 44 + bytes;
            c->status = c->from ? 206 : 200;
            c->pos = c->from;
            if (S->lose_parts > 0) S->lose_parts--, c->cut = c->from + (c->res_n - c->from) / 2;
        } else if (strncmp(rest, "/next", 5) == 0) {
            int after = 0, wait = 0;
            if (c->lost || S->lose_next > 0) {   // lost in a gap: on this connection nothing comes any more
                if (!c->lost) S->lose_next--;
                c->lost = true;
                sim_advance((int64_t)c->timeout * 1000);
                c->status = -1;
                return;
            }
            sscanf(rest, "/next?after=%d&wait=%d", &after, &wait);
            // long poll in pieces of c->timeout, like select() in the real client
            int64_t give_up = S->now + (int64_t)c->timeout * 1000;
            while (ready_parts(j) <= after && !job_done(j) && S->now < c->sent + wait * 1000000LL) {
                if (S->now >= give_up) { c->status = -1; return; }
                sim_advance(50000);
            }
            bool have = ready_parts(j) > after, more = have ? after + 1 < j->parts : !job_done(j);
            char b[120];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "status", !job_done(j) ? "thinking" : j->empty ? "error" : "done");
            if (j->empty) cJSON_AddStringToObject(o, "empty", "yes");
            snprintf(b, sizeof(b), "Question %d", i + 1);
            add_text(o, "transcript", b);
            cJSON_AddStringToObject(o, "ready", have ? "yes" : "no");
            cJSON_AddStringToObject(o, "more", more ? "yes" : "no");
            cJSON_AddNumberToObject(o, "part", have ? after + 1 : after);
            snprintf(b, sizeof(b), "%s%s/api/jobs/%s/parts/%d?n=%d.%d", S->part_no_address ? "" : "http://",
                     S->part_no_address ? "" : s_host == 2 ? "mac" : "srv", j->id, after + 1, i + 1, after + 1);
            cJSON_AddStringToObject(o, "url", have ? b : "");
            if (S->todo[0] && job_done(j)) cJSON_AddStringToObject(o, "do", S->todo);
            snprintf(b, sizeof(b), "Part %d.%d", i + 1, after + 1);
            if (have) add_text(o, "text", b); else cJSON_AddStringToObject(o, "text", "");
            reply(c, o);
        } else {
            reply(c, job_json(i, false));
        }
    }
}

void sim_other_box(void)
{
    sim_job_t *j = &S->jobs[S->jobs_n++];
    memset(j, 0, sizeof(*j));
    snprintf(j->id, sizeof(j->id), "00000000-0000-4000-8000-%012d", S->jobs_n);
    strcpy(j->device, "d4e5f6");
    strcpy(j->who, "owner");
    const time_t t = sim_time(NULL);
    strftime(j->created, sizeof(j->created), "%Y-%m-%dT%H:%M:%S+00:00", gmtime(&t));
    j->srv = 1;
    j->parts = 2;
    j->at = S->now;
}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg)
{
    if (strncmp(cfg->url, "http://", 7) != 0) return NULL;   // like the real one
    esp_http_client_handle_t c = calloc(1, sizeof(*c));
    strlcpy(c->url, cfg->url, sizeof(c->url));
    c->method = cfg->method;
    c->timeout = cfg->timeout_ms;
    c->req = calloc(1, 1);
    return c;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v)
{
    unsigned from;
    if (strcmp(k, "Authorization") == 0 && strncmp(c->url, box_server_url(), 10) != 0) S->leaks++;
    if (strcmp(k, "Range") == 0 && sscanf(v, "bytes=%u-", &from) == 1) c->from = from;
    return ESP_OK;
}
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t c, const char *d, int n)
{
    c->req = realloc(c->req, (size_t)n + 1);
    memcpy(c->req, d, (size_t)n);
    c->req_n = (size_t)n;
    c->req[n] = 0;
    return ESP_OK;
}

// Does a packet get through right now? Wi-Fi there, tunnel (if needed) up, server on, nothing stuck
static bool path_ok(void) { return S->wlan && !S->frozen && S->server_up && box_server_path(); }
// Like the real client: blocks at most for c->timeout. true = it goes on
static bool wait_path(esp_http_client_handle_t c)
{
    if (path_ok() && !(S->mac_off && strncmp(c->url, "http://mac", 10) == 0)) return true;
    sim_advance((int64_t)c->timeout * 1000);
    return false;
}
probe_t net_probe(const char *url, int timeout_ms, bool (*stop)(void))
{
    if (!S->wlan) { sim_advance(1000); return PROBE_REFUSED; }
    if (!box_server_path()) S->requests++;   // ends up at a stranger's device
    for (int64_t end = S->now + (int64_t)timeout_ms * 1000; S->now < end;) {
        if (stop && stop()) return PROBE_STOPPED;
        if (path_ok()) { sim_advance(5000); return PROBE_OK; }
        sim_advance(100000);
    }
    return PROBE_TIMEOUT;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len)
{
    if (!S->wlan) { sim_advance(1000); return ESP_FAIL; }
    if (!wait_path(c)) return ESP_FAIL;
    sim_advance(20000);
    return ESP_OK;
}
int esp_http_client_write(esp_http_client_handle_t c, const char *d, int n)
{
    if (!wait_path(c)) return 0;
    if (c->busy - S->now > (int64_t)c->timeout * 1000) {
        sim_advance((int64_t)c->timeout * 1000);
        return 0;
    }
    if (c->busy > S->now) sim_advance(c->busy - S->now);
    c->busy = S->now + (S->rate ? (int64_t)n * 1000000 / S->rate : n / 4);
    c->req = realloc(c->req, c->req_n + (size_t)n + 1);
    memcpy(c->req + c->req_n, d, (size_t)n);
    c->req_n += (size_t)n;
    c->req[c->req_n] = 0;
    return n;
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c)
{
    if (c->busy > S->now) {   // the rest is still on its way
        const int64_t rest = c->busy - S->now, max = (int64_t)c->timeout * 1000;
        sim_advance(rest < max ? rest : max);
        if (rest > max) return -ESP_ERR_HTTP_EAGAIN;
    }
    if (!wait_path(c)) return -ESP_ERR_HTTP_EAGAIN;
    if (!c->sent) c->sent = S->now, S->requests++;
    if (!c->served) {
        serve(c);
        if (c->status == -1 && (strstr(c->url, "/next") || strstr(c->url, "/dictate"))) return -ESP_ERR_HTTP_EAGAIN;
        c->served = true;   // if the server has it, it counts, even if the box does not wait for the answer
    }
    const int64_t rest = c->sent + S->latency - S->now, max = (int64_t)c->timeout * 1000;
    if (rest > 0) sim_advance(rest < max ? rest : max);
    return rest > max ? -ESP_ERR_HTTP_EAGAIN : (int64_t)(c->res_n - c->from);
}
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int ms) { c->timeout = ms; return ESP_OK; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->status; }
int64_t esp_http_client_get_content_length(esp_http_client_handle_t c) { return (int64_t)(c->res_n - c->from); }
int esp_http_client_read(esp_http_client_handle_t c, char *b, int n)
{
    if (!wait_path(c) || (S->parts_down && strstr(c->url, "/parts/"))) {
        if (path_ok()) sim_advance((int64_t)c->timeout * 1000);
        return -ESP_ERR_HTTP_EAGAIN;
    }
    const size_t end = c->cut ? c->cut : c->res_n;
    size_t k = end - c->pos < (size_t)n ? end - c->pos : (size_t)n;
    if (S->rate && k) {
        const size_t most = (size_t)((int64_t)S->rate * c->timeout / 1000);
        if (k > most) k = most;
        sim_advance((int64_t)k * 1000000 / S->rate);
    }
    if (k) memcpy(b, c->res + c->pos, k);
    c->pos += k;
    return (int)k;
}
int esp_http_client_read_response(esp_http_client_handle_t c, char *b, int n) { return esp_http_client_read(c, b, n); }
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return c->pos >= c->res_n; }
esp_err_t esp_http_client_perform(esp_http_client_handle_t c)
{
    esp_err_t e = esp_http_client_open(c, 0);
    if (e == ESP_OK) esp_http_client_fetch_headers(c);
    return e;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { free(c->req); free(c->res); free(c); return ESP_OK; }

// ---------------------------------------------------------------- running a story
void sim_reset(void)
{
    if (!S) S = mmap(NULL, sizeof(*S), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    memset(S, 0, sizeof(*S));
    S->wlan = S->server_up = true;
    S->server = 1;
    strcpy(S->who, "owner");
    S->parts = 2;
    S->delay = 3000000;
    strcpy(S->dir, "/tmp/kiste-XXXXXX");
    if (!mkdtemp(S->dir) || chdir(S->dir) != 0) exit(2);
    mkdir("sdcard", 0755);
}
void sim_run(double s)
{
    s_end = s_boot + (int64_t)(s * 1e6);
    s_running = true;
    if (!setjmp(s_out)) s_engine(NULL);
    s_running = false;
}
extern char __start_rtc_data[] __attribute__((weak)), __stop_rtc_data[] __attribute__((weak));   // the linker knows them
void sim_boot(void (*script)(void), bool deepsleep)
{
    static char *rtc;
    const size_t n = __stop_rtc_data - __start_rtc_data;
    if (n && !rtc) rtc = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    fflush(stdout);
    pid_t p = fork();
    if (p == 0) {
        s_boot = S->now;
        s_deepsleep = deepsleep;
        srand((unsigned)(S->now / 1000) + 7);
        if (n && deepsleep) memcpy(__start_rtc_data, rtc, n);
        script();
        if (n) memcpy(rtc, __start_rtc_data, n);
        fflush(stdout);
#ifdef KISTE_COVERAGE
        extern void __gcov_dump(void);
        __gcov_dump();   // _exit() would leave it out
#endif
        _exit(0);
    }
    int st;
    waitpid(p, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        printf("    simulated start broke off (signal %d, code %d)\n", WTERMSIG(st), WEXITSTATUS(st));
        S->failed_starts++;
    }
}
