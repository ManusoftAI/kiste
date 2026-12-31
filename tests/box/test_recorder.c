// Recording a meeting (meeting.c): two tasks, the microphones, the encoder, and everything that can end it.
// The card is a folder, the encoder writes numbered packets.
#include <sys/resource.h>
#include <sys/stat.h>
#include <signal.h>
#include "idf_stub.h"
#include "steps.h"
#include "storage_service.h"

// What only this file of the firmware needs of ESP-IDF
#define MALLOC_CAP_INTERNAL 0
#define heap_caps_aligned_alloc(a, n, c) malloc(n)
#define heap_caps_get_free_size(c) 100000
#define BSP_EXTRA_AUDIO_OWNER_MEETING 3
#define uxTaskGetStackHighWaterMark(t) 1000
#define vTaskDelete(t) ((void)0)
#define vTaskDeleteWithCaps(t) ((void)0)
#define vTaskSuspend(t) do { for (;;) steps_pause(&s_enc); } while (0)
#define ESP_OPUS_ENC_FRAME_DURATION_20_MS 20
#define ESP_OPUS_ENC_APPLICATION_VOIP 1
typedef struct { uint64_t free_bytes; } storage_service_info_t;
typedef struct { int sample_rate, channel, bits_per_sample, bitrate, frame_duration, application_mode, complexity; bool enable_vbr; } esp_opus_enc_config_t;
typedef struct { uint8_t *buffer; uint32_t len; } esp_audio_enc_in_frame_t;
typedef struct { uint8_t *buffer; uint32_t len, encoded_bytes; } esp_audio_enc_out_frame_t;
typedef struct { size_t from, to, used; struct { size_t len; uint8_t d[1275]; } p[4096]; } *MessageBufferHandle_t;

static steps_t s_enc;                     // the task of the encoder. The other one is run by the test itself
static struct {
    int pct, frame_bytes, level, busy_sessions, fail_reads, drop_out;   // drop_out: every read from this one on fails
    bool charging, no_battery, ota, setup, talking, no_buffer, no_task, no_enc_task, no_card, no_room;
    bool no_encoder, no_codec, no_gain, encoder_fails, hog;             // hog: the card does nothing while the encoder runs
    int64_t now;
} set;
static struct { int frames, resets, wakes, looks, leases, sessions, encoded; bool aside; } got;
static void (*s_task)(void *);
static void (*s_on_frame)(int);
static int64_t s_us = 1000000;

esp_err_t storage_service_get_info(storage_service_info_t *i) { i->free_bytes = set.no_room ? 1000 : 1000000000ull; return ESP_OK; }
static MessageBufferHandle_t buffer_new(void) { return set.no_buffer ? NULL : calloc(1, sizeof(*(MessageBufferHandle_t)0)); }
#define xMessageBufferCreateWithCaps(n, c) buffer_new()
#define xMessageBufferReset(b) ((b)->from = (b)->to = (b)->used = 0)
static size_t xMessageBufferSend(MessageBufferHandle_t b, const void *d, size_t n, int wait)
{
    if (b->used + n + 4 > 128 * 1024) return 0;
    b->used += n + 4;
    b->p[b->to % 4096].len = n;
    memcpy(b->p[b->to++ % 4096].d, d, n);
    return n;
}
static void encoder_task(void *arg);
static size_t xMessageBufferReceive(MessageBufferHandle_t b, void *d, size_t max, int wait)
{
    if (b->from == b->to && wait) steps_go(&s_enc, encoder_task);
    if (b->from == b->to) return 0;
    const size_t n = b->p[b->from % 4096].len;
    memcpy(d, b->p[b->from++ % 4096].d, n);
    b->used -= n + 4;
    return n;
}
static int esp_opus_enc_open(const esp_opus_enc_config_t *c, size_t n, void **e) { *e = (void *)1; return set.no_encoder; }
static int esp_opus_enc_get_frame_size(void *e, int *in, int *out) { *in = set.frame_bytes; *out = 200; return 0; }
static void esp_opus_enc_reset(void *e) { got.resets++; }
static void esp_opus_enc_close(void *e) {}
static int esp_opus_enc_process(void *e, esp_audio_enc_in_frame_t *in, esp_audio_enc_out_frame_t *o)
{
    memset(o->buffer, 0, 100);
    memcpy(o->buffer, &got.encoded, 4);
    got.encoded++;
    o->encoded_bytes = 100;
    s_us += 3000;
    return set.encoder_fails;
}
#undef bsp_extra_codec_init
#define bsp_extra_codec_init() (set.no_codec ? ESP_FAIL : ESP_OK)
#define bsp_extra_codec_set_mic_gain(m, g) (set.no_gain ? ESP_FAIL : ESP_OK)
#define esp_random() 0xabcdu
#include "../../box/firmware/components/MeetingApp/meeting.c"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

int64_t esp_timer_get_time(void) { return s_us; }
void sim_advance(int64_t us) { s_us += us; }
time_t sim_time(time_t *t) { return set.now; }
void sim_log(char l, const char *t, const char *f, ...) {}
int sim_task_create(void (*fn)(void *), const char *name, TaskHandle_t *out)
{
    const bool enc = !strcmp(name, "meet_enc");
    if (enc ? set.no_enc_task : set.no_task) return pdFALSE;
    if (enc) s_enc = (steps_t){0}; else s_task = fn;
    return pdPASS;
}
esp_err_t bsp_extra_audio_session_acquire(int o) { if (set.busy_sessions > 0) { set.busy_sessions--; return ESP_FAIL; } got.sessions++; return ESP_OK; }
void bsp_extra_audio_session_release(int o) { got.sessions--; }
esp_err_t bsp_extra_i2s_read(void *b, size_t n, size_t *done, uint32_t to)
{
    if (!set.hog) steps_pause(&s_enc);
    s_us += 20000;
    got.frames++;
    if (s_on_frame) s_on_frame(got.frames);
    if (set.fail_reads > 0) { set.fail_reads--; return ESP_FAIL; }
    if (set.drop_out && got.frames >= set.drop_out) return ESP_FAIL;
    for (size_t i = 0; i < n / 2; i++) ((int16_t *)b)[i] = (int16_t)(i % 4 == 1 ? 9 : i % 8 < 4 ? set.level : -set.level);
    *done = n;
    return ESP_OK;
}
esp_err_t storage_service_acquire(storage_service_lease_t *l) { if (set.no_card) return ESP_FAIL; got.leases++; return ESP_OK; }
void storage_service_release(storage_service_lease_t *l) { got.leases--; }
bool box_battery_get(int *pct, int *mv, bool *chg) { *pct = set.pct; *mv = 3700; *chg = set.charging; return !set.no_battery; }
bool box_ota_busy(void) { return set.ota; }
bool box_setup_active(void) { return set.setup; }
bool ve_set_aside(bool on) { if (on && set.talking) return false; got.aside = on; return true; }
bool box_power_wake(void) { got.wakes++; return true; }
int cfg_server_id(void) { return 2; }
void meeting_upload_look(void) { got.looks++; }

static meet_status_t now(void) { meet_status_t s; meeting_get(&s); return s; }
static void fresh(void)
{
    memset(&set, 0, sizeof(set));
    memset(&got, 0, sizeof(got));
    set.pct = 80;
    set.level = 6000;
    set.frame_bytes = 960;
    set.now = 1798000000;
    s_on_frame = NULL;
}
static int s_until;
static bool s_seen;
static void stop_then(int frame)
{
    if (frame == s_until - 1) s_seen = now().state == MEET_RECORDING && now().level == 50;
    if (frame == s_until) meeting_stop();
}
// One recording: `frames` of 20 ms from the microphones, then somebody stops it. Returns how it ended
static meet_note_t recorded(int frames)
{
    s_until = frames;
    if (!s_on_frame) s_on_frame = stop_then;
    if (!meeting_start()) return now().note;
    CHECK(now().state == MEET_STARTING && got.aside && !meeting_start());
    s_task(NULL);
    // However it ended: everything is given back
    CHECK(now().state == MEET_IDLE && !got.aside && !got.leases && !got.sessions && got.looks == 1 && now().level == 0);
    return now().note;
}
static char s_text[200];
static const char *file(const char *id, const char *name)   // id: how it begins. The folder goes away, the next one may have the same name
{
    char cmd[300];
    snprintf(cmd, sizeof(cmd), "cat sdcard/kiste/meetings/%s*/%s 2>/dev/null", id, name);
    FILE *f = popen(cmd, "r");
    const size_t n = fread(s_text, 1, sizeof(s_text) - 1, f);
    s_text[n] = 0;
    pclose(f);
    return s_text;
}
static void tidy(void) { if (system("rm -r sdcard/kiste 2>/dev/null")) {} }
static bool ended(const char *why) { const bool ok = strstr(file("", "end.json"), why); if (!ok) printf("  end.json: %s\n", s_text); tidy(); return ok; }
static void battery_low(int frame) { if (frame == 400) set.pct = 4; if (frame > 2000) meeting_stop(); }
static struct rlimit s_was;
static void card_full(int frame)
{
    if (frame != 100) return;
    struct rlimit tight = s_was;
    tight.rlim_cur = 9000;
    setrlimit(RLIMIT_FSIZE, &tight);
}

int main(void)
{
    char dir[] = "/tmp/kiste-recorder-XXXXXX";
    if (!mkdtemp(dir) || chdir(dir) != 0 || mkdir("sdcard", 0775)) return 2;
    setenv("TZ", "UTC", 1);

    // Four seconds. The first 300 ms are left out, the converters settle
    fresh();
    CHECK(recorded(15 + 200) == MEET_OK && s_seen && now().seconds == 3 + 1 && got.encoded == 200 && !got.wakes);
    CHECK(strstr(file("20261223-", "meta.json"), "\"t\":1798000000,\"srv\":2"));
    CHECK(strstr(file("20261223-", "end.json"), "\"ms\":4000"));
    CHECK(ended("stopped"));

    // A new piece after five minutes, which can be decoded by itself. Too loud is noticed, not lost
    fresh();
    set.level = 32767;
    CHECK(recorded(15 + 5 * 60 * 50 + 50) == MEET_OK && got.resets == 1 && now().seconds == 301);
    CHECK(file("", "001.opus")[0] == 'O' && ended("stopped"));

    // Without a clock
    fresh();
    set.now = 5;
    CHECK(recorded(50) == MEET_OK && strstr(file("undated-abcd", "meta.json"), "\"t\":0") && ended("stopped"));

    // Not now
    fresh();
    set.ota = true;
    CHECK(recorded(50) == MEET_UPDATE);
    fresh();
    set.setup = true;
    CHECK(recorded(50) == MEET_UPDATE);
    fresh();
    set.talking = true;
    CHECK(recorded(50) == MEET_BUSY && now().state == MEET_IDLE);
    fresh();
    set.pct = 9;
    CHECK(recorded(50) == MEET_BATTERY);
    set.charging = true;
    CHECK(recorded(50) == MEET_OK && ended("stopped"));
    fresh();
    set.no_battery = true;   // no value yet
    CHECK(recorded(50) == MEET_OK && ended("stopped"));
    fresh();
    set.no_task = true;
    CHECK(recorded(50) == MEET_AUDIO && !got.aside);
    fresh();
    set.no_buffer = true;
    free(s_packets);
    s_packets = NULL;
    CHECK(recorded(50) == MEET_AUDIO && !got.aside);

    // The card
    fresh();
    set.no_card = true;
    CHECK(recorded(50) == MEET_NO_CARD && !got.wakes);
    fresh();
    set.no_room = true;
    CHECK(recorded(50) == MEET_FULL && !got.wakes);
    fresh();
    CHECK(rename("sdcard", "away") == 0 && recorded(50) == MEET_CARD && got.wakes == 1 && rename("away", "sdcard") == 0);
    fresh();
    set.hog = true;   // it hangs: 128 KB of packets wait, then it is over
    CHECK(recorded(5000) == MEET_CARD && got.encoded > 1000 && got.encoded < 1400 && ended("card"));
    fresh();
    signal(SIGXFSZ, SIG_IGN);
    getrlimit(RLIMIT_FSIZE, &s_was);
    s_on_frame = card_full;
    CHECK(recorded(0) == MEET_CARD && got.wakes == 1);
    setrlimit(RLIMIT_FSIZE, &s_was);
    tidy();

    // Almost empty while it runs: it ends by itself, and what was said is there
    fresh();
    s_on_frame = battery_low;
    CHECK(recorded(0) == MEET_BATTERY && got.frames < 600 && got.wakes == 1 && now().seconds == 10 && ended("battery"));

    // The microphones and the encoder
    fresh();
    set.no_enc_task = true;
    CHECK(recorded(50) == MEET_AUDIO && got.wakes == 1 && ended("audio"));
    fresh();
    set.no_encoder = true;
    CHECK(recorded(50) == MEET_AUDIO && ended("audio"));
    fresh();
    set.frame_bytes = 320;
    CHECK(recorded(50) == MEET_AUDIO && ended("audio"));
    fresh();
    set.no_codec = true;
    CHECK(recorded(50) == MEET_AUDIO && ended("audio"));
    fresh();
    set.no_gain = true;
    CHECK(recorded(50) == MEET_AUDIO && ended("audio"));
    fresh();
    set.encoder_fails = true;
    CHECK(recorded(50) == MEET_AUDIO && ended("audio"));
    fresh();
    set.busy_sessions = 3;   // the voice engine is about to finish
    CHECK(recorded(50) == MEET_OK && ended("stopped"));
    fresh();
    set.busy_sessions = 100;
    CHECK(recorded(50) == MEET_AUDIO && set.busy_sessions == 89 && ended("audio"));
    fresh();
    set.fail_reads = 90;   // for a moment
    CHECK(recorded(200) == MEET_OK && ended("stopped"));
    fresh();
    set.drop_out = 150;    // for good
    CHECK(recorded(5000) == MEET_AUDIO && got.wakes == 1 && now().seconds == 2 && ended("audio"));

    char cmd[80];
    snprintf(cmd, sizeof(cmd), "rm -r -- '%s'", dir);
    if (system(cmd) != 0) return 2;
    printf("Recording a meeting: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
