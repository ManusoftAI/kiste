// Sending meetings and their list (meeting_upload.c): the card is a folder, the server is below
#include <sys/stat.h>
#include "idf_stub.h"
#include "steps.h"
#include "../../box/firmware/components/MeetingApp/meeting_upload.c"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

static steps_t s_steps;
static int64_t s_us = 1000000;
static time_t s_now = 1798027200;         // 23 Dec 2026, 12:00
static int s_server = 1, s_pct = 80, s_gongs, s_alone_done, s_notified, s_status = 200, s_asks, s_list_status = 200;
static bool s_talking, s_aside, s_ota, s_offline, s_muted, s_charging, s_awake, s_no_card, s_is_alone, s_half, s_dark;
static const char *s_list = "{\"meetings\":[]}";
static char s_got[2000];                  // what has arrived: "m1/meta.json m1/000.opus ..."
static struct { char url[256]; bool post, open; long want, have; } s_req;
static void (*s_on_write)(void);

int64_t esp_timer_get_time(void) { return s_us; }
time_t sim_time(time_t *t) { return s_now; }
void sim_log(char l, const char *t, const char *f, ...) {}
int sim_task_create(void (*fn)(void *), const char *name, TaskHandle_t *out) { *out = (void *)1; return pdPASS; }
void sim_notify(TaskHandle_t t) { s_notified = 1; }
uint32_t sim_notify_take(void) { steps_pause(&s_steps); const int n = s_notified; s_notified = 0; return (uint32_t)n; }
void sim_wifi_ps(int type) {}
int cfg_server_id(void) { return s_server; }
int cfg_tune(int which)
{
    static const int DEFAULTS[] = {
#define X(name, def, min, max) def,
        BOX_TUNES(X)
#undef X
    };
    return DEFAULTS[which];
}
const char *box_server_url(void) { return "http://s"; }
const char *box_token(void) { return "t"; }
const char *box_device(void) { return "box"; }
bool box_ota_busy(void) { return s_ota; }
bool ve_in_use(void) { return s_talking; }
bool ve_aside(void) { return s_aside; }
bool ve_online(void) { return !s_offline; }
bool ve_get_muted(void) { return s_muted; }
void ve_keep_awake(bool on) { s_awake = on; }
void ve_gong(void) { s_gongs++; }
bool box_power_alone(void) { return s_is_alone; }
void box_power_alone_done(void) { s_alone_done++; }
box_screen_t box_power_screen(void) { return s_dark ? BOX_SCREEN_OFF : BOX_SCREEN_ON; }
bool box_battery_get(int *pct, int *mv, bool *chg) { *pct = s_pct; *chg = s_charging; return true; }
esp_err_t storage_service_acquire(storage_service_lease_t *l) { return s_no_card ? ESP_FAIL : ESP_OK; }
void storage_service_release(storage_service_lease_t *l) {}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{
    memset(&s_req, 0, sizeof(s_req));
    snprintf(s_req.url, sizeof(s_req.url), "%s", c->url + strlen("http://s/api/box/meetings"));
    s_req.post = c->method == HTTP_METHOD_POST;
    return (void *)1;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v) { return ESP_OK; }
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len) { s_req.want = len; return (s_req.post ? s_status : s_list_status) ? ESP_OK : ESP_FAIL; }
int esp_http_client_write(esp_http_client_handle_t c, const char *d, int n) { if (s_on_write) s_on_write(); const int k = n > 5000 ? 5000 : n; s_req.have += k; return k; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c)
{
    if (!s_req.post) { s_asks++; CHECK(!strcmp(s_req.url, "?device=box")); return 0; }
    CHECK(s_req.have == s_req.want && strstr(s_req.url, "?device=box"));
    if (s_status == 200) sprintf(s_got + strlen(s_got), "%.*s ", (int)(strchr(s_req.url, '?') - s_req.url - 1), s_req.url + 1);
    return 0;
}
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return s_req.post ? s_status : s_list_status; }
int esp_http_client_read_response(esp_http_client_handle_t c, char *b, int n) { strcpy(b, s_list); return (int)strlen(s_list); }
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return !s_half; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { return ESP_OK; }

static void meeting(const char *id, int64_t t, int server, int seconds)
{
    uint8_t p[300] = {0};
    CHECK(mf_begin(id, t, server));
    for (int i = 0; i < seconds * 50; i++) mf_packet(p, sizeof(p));
    CHECK(mf_end("stopped"));
}
static void after(int s) { s_us += s * 1000000LL; steps_go(&s_steps, upload_task); }
static bool arrived(const char *all) { const bool ok = !strcmp(s_got, all); if (!ok) printf("  arrived: \"%s\"\n", s_got); s_got[0] = 0; return ok; }
static bool here(const char *id) { char p[100]; snprintf(p, sizeof(p), "sdcard/kiste/meetings/%s", id); return access(p, F_OK) == 0; }
static ml_item_t s_shown[ML_MAX];
static int s_n;
static bool s_on;
static unsigned items(void) { return meeting_list_get(0, s_shown, &s_n, &s_on); }
static void somebody_talks(void) { if (strstr(s_req.url, ".opus")) s_talking = true; }   // in the middle of it
#define LIST(id, state, done) "{\"meetings\":[{\"id\":\"" id "\",\"t\":1798000000,\"s\":2,\"state\":\"" state "\",\"done\":" done ",\"title\":\"Roof\"}]}"

int main(void)
{
    char dir[] = "/tmp/kiste-upload-XXXXXX";
    if (!mkdtemp(dir) || chdir(dir) != 0 || mkdir("sdcard", 0775)) return 2;
    setenv("TZ", "UTC", 1);

    // Before it was started
    ml_item_t news;
    CHECK(items() == 0 && !meeting_news(&news, true) && meeting_alarm() == 0);
    meeting_upload_look();
    meeting_list_ask();
    s_is_alone = true;   // the alarm woke the box, nobody is there
    CHECK(meeting_upload_start() && meeting_upload_start() && s_rtc.tries == 1);
    after(0);

    // A short one goes out in order. Then the box stays awake until it is written down
    meeting("m1", 1798000000, 1, 2);
    s_list = LIST("m1", "writing", "false");
    after(1);
    CHECK(arrived("m1/meta.json m1/000.opus m1/end.json ") && meeting_upload_state() == MEET_ALL_SENT && s_awake);
    CHECK(s_alone_done == 1 && s_rtc.waiting && s_rtc.tries == 0 && s_rtc.seconds == 2);
    s_is_alone = false;
    CHECK(items() && s_n == 1 && s_on && s_shown[0].state == ML_WRITING && !strcmp(s_shown[0].title, "Roof"));
    CHECK(meeting_list_get(s_version, s_shown, &s_n, &s_on) == s_version);

    // If the box sleeps meanwhile: when should it wake up?
    CHECK(meeting_alarm() == 180);
    s_pct = 10;
    CHECK(meeting_alarm() == 0);
    s_charging = true;
    CHECK(meeting_alarm() == 180);
    s_charging = false;
    s_pct = 80;
    s_muted = true;   // no gong to wait for
    CHECK(meeting_alarm() == 0);
    s_muted = false;

    // It is done: gong, and the card has room again
    s_list = LIST("m1", "ready", "true");
    after(5);
    CHECK(!here("m1") && s_gongs == 1 && !s_rtc.waiting && meeting_alarm() == 0);
    CHECK(meeting_news(&news, false) && !strcmp(news.id, "m1") && meeting_news(NULL, true) && !meeting_news(&news, true));
    after(5);
    CHECK(!s_awake && items() && s_n == 1);
    const int asks = s_asks;
    after(600);
    CHECK(s_asks == asks);   // nothing left to ask for

    // The server is away: again after half a minute, not all the time. A new recording does not wait for that
    meeting("m2", 1798000100, 1, 2);
    s_status = 0;
    s_list_status = 0;
    meeting_upload_look();
    CHECK(meeting_upload_state() == MEET_WAITING);
    after(1);
    CHECK(arrived("") && meeting_upload_state() == MEET_WAITING && !s_awake);
    s_status = s_list_status = 200;
    after(10);
    CHECK(arrived(""));
    after(25);
    CHECK(arrived("m2/meta.json m2/000.opus m2/end.json "));
    meeting("m3", 1798000200, 1, 2);
    s_status = 404;   // it does not want it: only after an hour, or if there is a new one
    meeting_upload_look();
    after(1);
    s_status = 200;
    after(1800);
    CHECK(arrived(""));
    after(1900);
    CHECK(arrived("m3/meta.json m3/000.opus m3/end.json "));

    // A question goes first. What broke off is sent again
    meeting("m4", 1798000300, 1, 2);
    s_on_write = somebody_talks;
    meeting_upload_look();
    after(1);
    CHECK(arrived("m4/meta.json ") && s_talking && s_req.have < s_req.want);
    s_on_write = NULL;
    after(60);
    CHECK(arrived(""));
    s_talking = false;
    after(60);
    CHECK(arrived("m4/000.opus m4/end.json "));
    meeting("m5", 1798000400, 1, 2);
    s_offline = true;
    meeting_upload_look();
    after(60);
    s_offline = false;
    s_ota = true;
    after(60);
    s_ota = false;
    s_aside = true;   // the next meeting is being recorded
    after(60);
    s_aside = false;
    CHECK(arrived(""));
    after(60);
    CHECK(arrived("m5/meta.json m5/000.opus m5/end.json "));

    // The list while somebody looks at it: what is on the card, too, and no gong for what can be seen
    s_list = LIST("m5", "ready", "true");
    meeting_list_open(true);
    after(5);
    CHECK(!here("m5") && !s_rtc.news && items() && s_n == 4 && s_shown[0].t == 1798000300 && s_on);
    s_half = true;   // half a list says nothing
    after(5);
    CHECK(items() && s_n == 4 && !s_on);
    s_half = false;
    s_list = "{\"error\":1}";
    after(5);
    CHECK(items() && !s_on);
    s_list = LIST("m4", "failed", "false");   // it stays on the card, but nobody waits for it
    s_no_card = true;                         // lent to a computer: the server still has its list
    after(5);
    CHECK(items() && s_n == 1 && s_on && s_shown[0].state == ML_FAILED);
    s_no_card = false;
    meeting("m6", 1798000600, 1, 2);
    meeting_upload_look();
    after(5);
    CHECK(arrived("m6/meta.json m6/000.opus m6/end.json ") && items() && s_n == 4 && s_shown[0].state != ML_SENDING);
    s_dark = true;
    const int dark = s_asks;
    after(3);
    CHECK(s_asks == dark);   // nobody can see it
    s_dark = false;
    meeting_list_open(false);

    // At night, and while muted, it is only shown
    const int gongs = s_gongs;
    s_now += 11 * 3600;
    s_list = LIST("m6", "ready", "true");
    meeting_list_ask();
    after(5);
    CHECK(!here("m6") && s_gongs == gongs && meeting_news(NULL, true));

    // Another server gets only what belongs to it
    s_now -= 11 * 3600;
    meeting("other", 1798000700, 2, 2);
    s_list = "{\"meetings\":[]}";
    after(3700);
    CHECK(arrived(""));
    s_server = 2;
    after(10);
    CHECK(arrived("other/meta.json other/000.opus other/end.json ") && items() && s_n == 1 && !strcmp(s_shown[0].id, "other"));

    // The card does not take the note that something has arrived: not over and over
    meeting("m7", 1798000800, 2, 2);
    chmod("sdcard/kiste/meetings/m7", 0555);
    meeting_upload_look();
    after(1);
    after(60);
    after(60);
    CHECK(arrived("m7/meta.json ") && meeting_upload_state() == MEET_WAITING);
    chmod("sdcard/kiste/meetings/m7", 0775);

    char cmd[80];
    snprintf(cmd, sizeof(cmd), "rm -r -- '%s'", dir);
    if (system(cmd) != 0) return 2;
    printf("Sending meetings: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
