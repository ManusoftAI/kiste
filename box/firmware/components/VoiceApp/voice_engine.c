#include "esp_system.h"
#include "voice_engine.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "box_battery.h"
#include "box_power.h"
#include "box_service.h"
#include "box_setup.h"
#include "rec_queue.h"
#include "box_config.h"
#include "box_tune.h"
#include "box_lang.h"
#include "assets/clip_battery_de.h"
#include "assets/clip_battery_en.h"
#include "net_probe.h"
#include <math.h>
#include "bsp_board_extra.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "decoder/esp_audio_dec.h"
#include "decoder/impl/esp_mp3_dec.h"
#include "simple_dec/esp_audio_simple_dec.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "voice";

// What is heard, for the tests on the PC (tests/box); empty on the box
#ifndef VE_TRACE
#define VE_TRACE(...) ((void)0)
#endif

#define RATE 24000
#define SLOTS 4                          // ES7210 TDM: mic1, echo reference, mic2, empty
#define CHUNK_FRAMES (RATE / 100)        // 10 ms
#define MAX_REC_S 60                     // without microSD (recording only in RAM)
#define MAX_REC_SD_S 600                 // with microSD: 10 min, against recording forever by accident
#define MIN_REC_MS 500                   // shorter = pressed by accident (pocket), dropped with a "tock"
#define OWNER BSP_EXTRA_AUDIO_OWNER_VOICE

#define EV_START BIT0
#define EV_STOP BIT1
#define EV_CANCEL BIT2
#define EV_SWITCH (1 << 8)               // change to another server (s_want)
#define EV_CHECK BIT3                    // look for missed answers
#define EV_JINGLE BIT4                   // play a system sound (start/update), see ve_play_jingle
#define EV_GONG (1 << 9)                 // something of an app is ready, see ve_gong
#define EV_AGAIN (1 << 10)               // read an earlier answer out again, see ve_read_again
#define EV_READ BIT5                     // read out the answer to a saved question (tapped)

#define BAT_LOW_PCT cfg_tune(TUNE_battery_warning)   // warn from here on (like the red symbol on the start screen)
#define BAT_OK_PCT (BAT_LOW_PCT + 10)    // only above this (or on the cable) the next warning counts again

#define NEXT_WAIT_S 7                    // so long the server holds back "no part yet". If the answer gets lost in a gap of
#define NEXT_LOST_MS 10000               // the Wi-Fi, the box only notices after NEXT_LOST_MS: both were 25 and 35 s
#define ANSWER_WAIT_S (15 * 60)          // the box does not wait longer (on battery it falls asleep earlier, the answer is fetched later)
#ifndef BOX_STATUS_REPORT
#define BOX_STATUS_REPORT 1              // battery report to the server (0 = off)
#endif
#define STATUS_EVERY_S 60                // how often the box reports battery and state to the server
#define CHECK_EVERY_MS (60 * 1000)       // how often to look for missed answers when idle
#define REPLAY_MAX_AGE_S (cfg_tune(TUNE_late_answers) * 3600)   // older missed answers are not read out any more
#define QUEUE_CHECK_MS (15 * 1000)       // while recordings/answers of the queue are open
#define RESEND_LIVE_US (120LL * 1000000)  // for this long after the recording, sending it late still counts as a normal question
#define GONG_AGAIN_US (20LL * 1000000)   // in the dark, sound the gong again if nothing was heard for this long
#define RESEND_CHECK_MS (2 * 1000)       // pause between two attempts during that time: somebody is waiting for the answer
#define HOLD_AWAKE_US (5LL * 60 * 1000000)   // for this long the box stays out of deep sleep for it
#define HOLD_MOST_US (15LL * 60 * 1000000)   // ... at most, if the server says that the answer takes longer, see tell_arrived

static EventGroupHandle_t s_ev;
static SemaphoreHandle_t s_lock;
static ve_status_t s_st;
static int16_t *s_pcm;                   // recording, 16 kHz mono, PSRAM (at most MAX_REC_S)
static size_t s_pcm_len;                 // samples in it
static bool s_rec_sd;                    // the current recording also goes to the microSD
static bool s_card_tried;                // tried to get it from RAM onto the microSD afterwards
static rq_item_t s_rec_meta;             // ID, time and note of the last recording
// Answers to recordings that were sent late: not read out but announced with a gong (NVS "late2").
// If a new question comes first, they move to the waiting list and are read out in order.
// All of what is sent late together gets one answer, and that belongs to the first of them. If the list is shorter than what
// came along from a run, the answer is lost (28.12.2026: 25 recordings, ten places).
#define LATE_MAX 40                      // 3.2 KB in NVS
typedef struct { char id[40]; char created[40]; } late_t;
static EXT_RAM_NOINIT_ATTR late_t s_late[LATE_MAX];   // internal memory is scarce; what counts is s_late_n
static int s_late_n;
static char s_late_id[40];               // shown, a tap reads it out
static int64_t s_done_at;                // when the last answer was finished
static int64_t s_rec_end;                // end of the last recording (esp_timer)
static bool s_resend_live;               // it did not get out: send it soon and read the answer out like for a normal question
static int64_t s_hold_since;             // since when the box has stayed awake for the queue
static int64_t s_hold_us = HOLD_AWAKE_US;   // and for how long
static int s_arrived;                    // recordings sent late since the server was last asked how long they take
static bool s_session;                   // the audio session is ours
// Board manager/display have started: only then touch the microSD. When the talk key wakes the box, the
// engine already runs while the display starts; its access to the card initialised the board manager a second
// time in parallel with main, and the box hung while waking up (only off/on helped).
static volatile bool s_board_ready;
static volatile int s_try;               // asked for by voice: only if it answers
static int64_t s_silent_at;              // when it did not (ve_server_silent), 0 = it did
static volatile int s_want;              // wanted server (cfg_server_id), 0 = none
static volatile bool s_new_servers;      // the setup was closed, maybe with other servers
// What belongs to a server is in NVS under its number. The first one keeps the names from before.
static const char *nkey(const char *name)
{
    static char k[16];
    const int id = cfg_server_id();
    if (id == 1) return name;
    snprintf(k, sizeof(k), "%s.%d", name, id);
    return k;
}
static bool s_rq_ready;                  // queue on the card has been read
static void (*s_fg_cb)(void);
static char s_last[40];                  // "created" of the last answer that is done (NVS)
static bool s_gong;                      // a gong before the next part of the answer (box was dark)
static volatile bool s_fg_pending;                // bring the voice app to the front as soon as somebody wakes the display
// Interrupting without loss: answers the box was still waiting for when the key was pressed again are read out
// in order after the new recording (first the old ones, then the new one). Who interrupts while an answer is read
// out has stopped it on purpose: the rest is not caught up, but the server tells the model what was not heard.
#define PENDING_MAX (LATE_MAX + 4)       // also for recordings that are sent late before a new question
typedef struct { char id[40]; char created[40]; int after; bool foreign; } pending_t;   // foreign: kids mode
static EXT_RAM_NOINIT_ATTR pending_t s_pending[PENDING_MAX];
static int s_pending_n;
static char s_cut[40];                   // answer that was interrupted while being read out, goes along with the next recording
static int s_cut_heard;                  // parts of it that were heard completely
// The same answer once more, in case the key was only pressed by accident: then it goes on
#define RESUME_US (5LL * 60 * 1000000)
static pending_t s_back;
static int64_t s_back_at;
static char s_back_by[40];               // the question that interrupted it, empty = did not get to the server (yet)
static bool s_too_short;                 // the last recording was dropped for that
static bool s_nothing_said;              // the last fetched answer says that nothing was understood
static volatile int64_t s_paused_at;     // deep sleep forgets the position: stay awake for a while
#define PAUSE_AWAKE_US (30LL * 60 * 1000000)
static volatile int64_t s_press_at;      // last key press: how long does the microphone take? (log)

// Copies text without cutting a character (umlaut) at the end
static void utf8_fit(char *s, size_t size)
{
    size_t n = strlen(s), i = n;
    if (n + 1 < size) return;   // nothing cut off
    while (i > 0 && ((uint8_t)s[i - 1] & 0xC0) == 0x80) i--;
    if (i == 0) return;
    const uint8_t c = (uint8_t)s[i - 1];
    const size_t need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    if (n - (i - 1) < need) s[i - 1] = 0;
}

static void text_copy(char *dst, const char *src, size_t size)
{
    strlcpy(dst, src, size);
    utf8_fit(dst, size);
}

// ------------------------------------------------------------------ Status

// Under s_lock
static char s_about[sizeof(((rq_item_t *)0)->about)], s_about_title[96];
static int64_t s_about_at;   // last sign of life of this conversation
#define ABOUT_US (10LL * 60 * 1000000)

static void forget_shown(void)   // under s_lock
{
    if (s_st.late || (s_st.state != VE_DONE && s_st.state != VE_ERROR && s_st.state != VE_IDLE)) return;
    s_st.transcript[0] = 0;
    s_st.answer[0] = 0;
    s_st.error[0] = 0;
    s_st.replay = false;
    s_st.state = VE_IDLE;
    s_st.seq++;
}

static void keep(void);

void ve_talk_about(const char *about, const char *title)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (strcmp(s_about, about ? about : "") != 0) forget_shown();   // what stands there was about something else
    strlcpy(s_about, about ? about : "", sizeof(s_about));
    strlcpy(s_about_title, title ? title : "", sizeof(s_about_title));
    s_about_at = esp_timer_get_time();
    keep();
    s_st.seq++;
    xSemaphoreGive(s_lock);
}

static bool about_now(void)   // under s_lock
{
    const ve_state_t s = s_st.state;
    const bool over = s == VE_IDLE || s == VE_DONE || s == VE_ERROR || s == VE_SAVED;
    if (s_about[0] && over && esp_timer_get_time() - s_about_at > ABOUT_US) {
        s_about[0] = 0;
        s_st.seq++;
    }
    return s_about[0];
}

bool ve_about(char *title, size_t n)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool yes = about_now();
    strlcpy(title, yes ? s_about_title : "", n);
    xSemaphoreGive(s_lock);
    return yes;
}

static ve_mode_t s_ve_mode;
static int64_t s_ve_mode_at;    // last sign of life in it

static ve_mode_t mode_now(void)   // under s_lock
{
    const ve_state_t s = s_st.state;
    const bool over = s == VE_IDLE || s == VE_DONE || s == VE_ERROR || s == VE_SAVED;
    if (s_ve_mode != VE_ASK && over && esp_timer_get_time() - s_ve_mode_at > ABOUT_US) {
        s_ve_mode = VE_ASK;
        s_st.seq++;
    }
    return s_ve_mode;
}

// Both last ten minutes, but on battery the box falls into deep sleep after two. The key wakes it and records in the dark:
// without this, what was meant as a dictation went off as a question.
static RTC_DATA_ATTR struct {
    time_t at;   // 0 = nothing
    ve_mode_t mode;
    char about[sizeof(s_about)], title[sizeof(s_about_title)];
} s_kept;

static void keep(void)   // under s_lock
{
    s_kept.at = time(NULL);
    s_kept.mode = mode_now();
    strlcpy(s_kept.about, about_now() ? s_about : "", sizeof(s_kept.about));
    strlcpy(s_kept.title, s_about_title, sizeof(s_kept.title));
}

static void go_on_after_sleep(void)   // before anybody else is there
{
    const time_t gone = time(NULL) - s_kept.at;   // this clock runs on during deep sleep, the timer does not
    if (!s_kept.at || gone < 0 || gone * 1000000LL > ABOUT_US) return;
    s_ve_mode = s_kept.mode;
    strlcpy(s_about, s_kept.about, sizeof(s_about));
    strlcpy(s_about_title, s_kept.title, sizeof(s_about_title));
    s_about_at = s_ve_mode_at = esp_timer_get_time() - gone * 1000000LL;
    if (s_ve_mode != VE_ASK || s_about[0]) ESP_LOGI(TAG, "goes on as before the sleep: mode %d%s", s_ve_mode, s_about[0] ? ", with a topic" : "");
}

void ve_set_mode(ve_mode_t mode)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (mode != mode_now()) {
        forget_shown();   // the last text or answer does not wait in the next one
        s_ve_mode = mode;
        s_st.seq++;
    }
    s_ve_mode_at = esp_timer_get_time();
    keep();
    xSemaphoreGive(s_lock);
}

ve_mode_t ve_get_mode(void)
{
    if (!s_lock || s_ve_mode == VE_ASK) return VE_ASK;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const ve_mode_t m = mode_now();
    xSemaphoreGive(s_lock);
    return m;
}

static void st_set(ve_state_t state)
{
    if (state == VE_DONE) s_done_at = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.state = state;
    s_st.seq++;
    s_about_at = s_ve_mode_at = esp_timer_get_time();
    keep();
    xSemaphoreGive(s_lock);
}

static void st_error(const char *msg)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_st.error, msg, sizeof(s_st.error));
    s_st.state = VE_ERROR;
    s_st.seq++;
    s_about_at = s_ve_mode_at = esp_timer_get_time();
    keep();
    xSemaphoreGive(s_lock);
    ESP_LOGW(TAG, "%s", msg);
}

void ve_get_status(ve_status_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_st;
    xSemaphoreGive(s_lock);
}

bool ve_dictated(char *out, size_t n)
{
    size_t len = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_st.state == VE_DONE && s_st.mode == VE_DICTATE && !s_st.late) {
        for (const char *c = s_st.answer; *c && len < n - 1; c++) out[len++] = *c == '\n' ? ' ' : *c;
        if ((s_st.answer[len] & 0xC0) == 0x80) {   // not half a letter
            while (len && (out[len - 1] & 0xC0) == 0x80) len--;
            if (len) len--;
        }
    }
    xSemaphoreGive(s_lock);
    out[len] = 0;
    return len > 0;
}

bool ve_get_muted(void) { return s_st.muted; }
ve_state_t ve_get_state(void) { return s_st.state; }
int ve_held(void) { return s_st.held; }
bool ve_has_new(void) { return s_st.late; }

// Muted and dark: nobody would notice an answer (no gong, no sound, the text disappears after a minute).
// So it goes to the gong list, and instead of the gong the display lights up with "new answer" (show_late).
static bool unnoticed(void) { return s_st.muted && box_power_screen() == BOX_SCREEN_OFF; }
bool ve_answer_started(void) { return s_st.answer[0] != 0; }

bool ve_busy(void)
{
    ve_state_t st = s_st.state;
    // Waiting (VE_THINKING) does not count: the display dims as when idle, ve_hold_awake keeps the box awake
    // Pause does not either: forgotten, it kept the display bright until the battery was empty
    return st == VE_RECORDING || st == VE_SENDING || (st == VE_SPEAKING && !s_st.paused);
}

bool ve_recording(void)
{
    return s_st.state == VE_RECORDING || (s_ev && (xEventGroupGetBits(s_ev) & EV_START));
}

bool ve_in_use(void)
{
    return ve_busy() || s_st.state == VE_THINKING || s_st.state == VE_SPEAKING || ve_recording();   // also while paused
}

bool ve_resting(void)
{
    const ve_state_t st = s_st.state;
    if (st != VE_IDLE && st != VE_DONE && st != VE_ERROR && st != VE_SAVED) return false;
    return !(s_st.muted && s_st.answer[0] && !s_st.hidden);   // muted, the answer is read on the display
}

void ve_set_muted(bool muted)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.muted = muted;
    s_st.seq++;
    xSemaphoreGive(s_lock);
    nvs_handle_t h;
    if (nvs_open("voice", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "mute", muted);
        nvs_commit(h);
        nvs_close(h);
    }
}

void ve_toggle_pause(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.paused = !s_st.paused;
    s_paused_at = esp_timer_get_time();
    s_st.seq++;
    xSemaphoreGive(s_lock);
}

bool ve_get_paused(void) { return s_st.paused; }

void ve_set_foreground_cb(void (*cb)(void)) { s_fg_cb = cb; }

static volatile bool s_aside;   // the microphone belongs to the meeting app
bool ve_aside(void) { return s_aside; }
void ve_stay_back(void) { s_fg_pending = false; }

// Wi-Fi power saving is off as long as the box is awake, it is asleep a minute later anyway. At one access point the
// box sometimes got nothing for minutes although connected, another client there did (24 Dec 2026). Switching with every
// question is the suspect, not proven.
// Only a meeting that is being recorded saves: it takes hours and needs no network.
static void wifi_ps(wifi_ps_type_t type)
{
    wifi_ps_type_t now;
    if (esp_wifi_get_ps(&now) != ESP_OK || now != type) esp_wifi_set_ps(type);
}

bool ve_set_aside(bool on)
{
    if (on && ve_in_use()) return false;
    s_aside = on;
    if (on && ve_recording()) {   // the key was pressed at the same moment: the question goes first
        s_aside = false;
        return false;
    }
    box_service_no_restart(on);
    if (!box_ota_busy()) wifi_ps(on ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
    if (!on && s_ev) xEventGroupSetBits(s_ev, EV_CHECK);   // what has come in the meantime?
    return true;
}

void ve_start_recording(void)
{
    if (s_aside) return;
    box_power_somebody();
    s_press_at = esp_timer_get_time();
    xEventGroupClearBits(s_ev, EV_STOP);   // from now on EV_STOP means: released after this press
    xEventGroupSetBits(s_ev, EV_START);
}
void ve_gong(void) { if (!s_st.muted) xEventGroupSetBits(s_ev, EV_GONG); }
void ve_stop_and_send(void) { xEventGroupSetBits(s_ev, EV_STOP); }
void ve_cancel(void) { xEventGroupSetBits(s_ev, EV_CANCEL); }

// Interrupt if the key was pressed again or cancelled
static bool interrupted(void)
{
    return s_aside || (xEventGroupGetBits(s_ev) & (EV_START | EV_CANCEL));
}

// The next part of an answer, loaded by a task of its own while the current one is being read out: so a gap in the Wi-Fi
// of some seconds is not heard. The engine asks (ahead_start) and takes it (ahead_take) or gives it up (ahead_drop).
static struct {
    volatile enum { AHEAD_IDLE, AHEAD_LOADING, AHEAD_DONE } state;
    volatile bool drop;                  // nobody wants it any more: the task throws it away and becomes free again
    volatile bool wanted;                // the engine waits for it already
    char job[40];
    int after;                           // the part after this one
    int status;                          // of the message about it, like http_get
    char *buf;                           // the message
    uint8_t *data;                       // the sound, NULL = the engine loads it itself
    size_t len;
} s_ahead;
static TaskHandle_t s_ahead_task;

// Stop waiting for the server? The loading task also stops when its part is given up
static bool cut_off(void)
{
    return interrupted() || (s_ahead.drop && xTaskGetCurrentTaskHandle() == s_ahead_task);
}

// Pause between two attempts: a key press ends it at once
static void pause_ms(int ms)
{
    xEventGroupWaitBits(s_ev, EV_START | EV_CANCEL, pdFALSE, pdFALSE, pdMS_TO_TICKS(ms));
}

// End the sound at once: interrupted or muted. When paused, wait here.
static bool stop_sound(void)
{
    while (s_st.paused && !s_st.muted && !interrupted()) vTaskDelay(pdMS_TO_TICKS(50));
    return interrupted() || s_st.muted;
}

// ------------------------------------------------------------------ Audio

static bool audio_open(void)
{
    if (s_session) return true;
    if (bsp_extra_audio_session_acquire(OWNER) != ESP_OK) return false;
    s_session = true;
    if (bsp_extra_codec_init() != ESP_OK ||
        bsp_extra_codec_set_voice_fs(RATE, CODEC_DEFAULT_BIT_WIDTH, SLOTS, BSP_EXTRA_ES7210_TDM_ALL_SLOTS_MASK,
                                     BSP_EXTRA_ES7210_PHYSICAL_FRONT_MIC_MASK) != ESP_OK) {
        bsp_extra_audio_session_release(OWNER);
        s_session = false;
        return false;
    }
    return true;
}

static void audio_close(void)
{
    if (!s_session) return;
    bsp_extra_codec_dev_stop();
    bsp_extra_audio_session_release(OWNER);
    s_session = false;
}

// ------------------------------------------------------------------ Signals
// Fixed meanings: pling = recording, plong = sent, tock = dropped/error, gong = answer is there,
// three notes down = finished reading out in the dark (tell_finished).
// They also play when muted: with a dark box they are the only feedback.
typedef enum { TONE_PLING, TONE_PLONG, TONE_TOCK } tone_t;
static void output_silence(void);

static void play_tone(tone_t tone)
{
    if (!audio_open()) return;
    VE_TRACE("%s", tone == TONE_PLING ? "pling" : tone == TONE_PLONG ? "plong" : "tock");
    float f1, f2, len, decay;
    switch (tone) {
    case TONE_PLING: f1 = 1318.5f; f2 = 1760.0f; len = 0.18f; decay = 18.0f; break;   // bright, upwards
    case TONE_PLONG: f1 = 784.0f;  f2 = 523.3f;  len = 0.26f; decay = 12.0f; break;   // lower, downwards
    default:         f1 = 196.0f;  f2 = 196.0f;  len = 0.09f; decay = 40.0f; break;   // short, dull
    }
    const int n = (int)(RATE * len);
    int16_t *out = heap_caps_malloc((size_t)n * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!out) return;
    for (int i = 0; i < n; i++) {
        float t = (float)i / RATE, half = len * 0.4f;
        float f = t < half ? f1 : f2;           // two short tones in a row
        float u = t < half ? t : t - half;
        float v = 0.28f * sinf(2 * (float)M_PI * f * u) * expf(-u * decay);
        if (tone == TONE_TOCK) v *= 1.4f;
        int edge = (int)(u * RATE);
        if (edge < 48) v *= edge / 48.0f;       // no click
        out[i * 2] = out[i * 2 + 1] = (int16_t)(v * 32767);
    }
    for (int i = 0; i < n; i += 2400) {
        int m = n - i < 2400 ? n - i : 2400;
        bsp_extra_i2s_write(out + i * 2, (size_t)m * 2 * sizeof(int16_t), NULL, 1000);
    }
    output_silence();
    free(out);
}

// ------------------------------------------------------------------ System sounds
// Start (cold start, not on wake-up), update begins, update done (first start of the new version).
// Can be left out of the build: CONFIG_BOX_SYSTEM_SOUNDS (Kconfig of this component).
static volatile int s_jingle = -1;

static void play_notes(const float *f, int count, float note_len, float decay)
{
    if (!audio_open()) return;
    const int per = (int)(RATE * note_len), n = per * count;
    int16_t *out = heap_caps_malloc((size_t)n * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!out) return;
    for (int i = 0; i < n; i++) {
        int k = i / per;
        float u = (float)(i - k * per) / RATE;
        float v = 0.24f * sinf(2 * (float)M_PI * f[k] * u) * expf(-u * decay);
        int edge = i - k * per;
        if (edge < 48) v *= edge / 48.0f;
        out[i * 2] = out[i * 2 + 1] = (int16_t)(v * 32767);
    }
    for (int i = 0; i < n; i += 2400) {
        int m = n - i < 2400 ? n - i : 2400;
        bsp_extra_i2s_write(out + i * 2, (size_t)m * 2 * sizeof(int16_t), NULL, 1000);
    }
    output_silence();
    free(out);
}

static bool play_jingle(int kind)
{
    static const float start[] = {523.3f, 659.3f, 784.0f};                 // C-E-G, calmly upwards
    static const float update[] = {784.0f, 784.0f, 1046.5f, 1046.5f};      // twice double: "something is going on"
    static const float updated[] = {523.3f, 659.3f, 784.0f, 1046.5f};      // C-E-G-C: new version is running
    if (!audio_open()) return false;
    switch (kind) {
    case VE_JINGLE_START:   play_notes(start, 3, 0.14f, 9.0f); break;
    case VE_JINGLE_UPDATE:  play_notes(update, 4, 0.11f, 16.0f); break;
    default:                play_notes(updated, 4, 0.16f, 8.0f); break;
    }
    return true;
}

// Read out in the dark: G-E-C downwards (start sound backwards) = that was all. As long as it is missing, more is to come.
// With a bright display one sees it, there only for those who want it (Settings, Sound).
static void tell_finished(void)
{
    if (s_st.muted || (box_power_screen() != BOX_SCREEN_OFF && !cfg_done_sound()) || interrupted()) return;
    static const float notes[] = {784.0f, 659.3f, 523.3f};
    VE_TRACE("done");
    play_notes(notes, 3, 0.12f, 14.0f);
    audio_close();
}

static SemaphoreHandle_t s_jingle_done;

// Wi-Fi power saving on again, unless an update is loading (that needs it off, see box_service.c)
static void ps_idle(void)
{
    if (!box_ota_busy()) wifi_ps(s_aside ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
}

// Runs in the update task before the download: waits until the sound is over. While flash is written,
// caches and tasks stop for moments again and again, and a sound playing at the same time crackles.
static void ota_started(void)
{
    if (!s_jingle_done) return;
    xSemaphoreTake(s_jingle_done, 0);
    ve_play_jingle(VE_JINGLE_UPDATE);
    xSemaphoreTake(s_jingle_done, pdMS_TO_TICKS(6000));
}

void ve_play_jingle(int kind)
{
#if CONFIG_BOX_SYSTEM_SOUNDS
    if (!s_ev) return;
    s_jingle = kind;
    xEventGroupSetBits(s_ev, EV_JINGLE);
#else
    (void)kind;
#endif
}

static void make_uuid(char *out);
static bool online(void);

// 24 kHz -> 16 kHz (3:2) while recording, with a small low-pass (mean of neighbours): 3 samples become 2.
// Needs the first sample of the next group of three, so it is one group behind.
static int s_ds[3], s_ds_n;

static int ds_push(int v, int16_t *out)
{
    if (s_ds_n < 3) {
        s_ds[s_ds_n++] = v;
        return 0;
    }
    const int a = s_ds[0], b = s_ds[1], c = s_ds[2];
    out[0] = (int16_t)((a * 2 + b) / 3);
    out[1] = (int16_t)((b + c * 2 + v) / 4);
    s_ds[0] = v;
    s_ds_n = 1;
    return 2;
}

static int ds_flush(int16_t *out)   // last full group (without a successor)
{
    if (s_ds_n < 3) return 0;
    const int a = s_ds[0], b = s_ds[1], c = s_ds[2];
    out[0] = (int16_t)((a * 2 + b) / 3);
    out[1] = (int16_t)((b + c * 3) / 4);
    s_ds_n = 0;
    return 2;
}

// Store 16 kHz samples: in RAM (up to MAX_REC_S) and, if possible, on the microSD
static void rec_store(const int16_t *x, int n)
{
    for (int i = 0; i < n && s_pcm_len < (size_t)RQ_RATE * MAX_REC_S; i++) s_pcm[s_pcm_len++] = x[i];
    if (s_rec_sd && !rq_rec_push(x, (size_t)n)) {
        s_rec_sd = false;   // the card is on strike: go on in RAM only (at most MAX_REC_S)
        ESP_LOGW(TAG, "recording: microSD fails, going on in RAM only");
    }
}

// Records until STOP/CANCEL/START comes or the maximum length is reached. true = send it.
// s_rec_meta.samples = length; s_rec_sd = complete on the microSD (queue).
static bool record(void)
{
    static int16_t chunk[CHUNK_FRAMES * SLOTS];
    static int16_t out16[CHUNK_FRAMES];   // 10 ms at 16 kHz = 160 samples (+ spare)
    // If this comes to nothing (too short, cancelled), the previous unsent recording stays the last one
    static rq_item_t before;
    before = s_rec_meta;
    s_pcm_len = 0;
    s_ds_n = 0;
    s_hold_since = 0;
    s_too_short = false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.rec_ms = 0;
    s_st.level = 0;
    s_st.transcript[0] = 0;
    s_st.answer[0] = 0;
    s_st.error[0] = 0;
    s_st.late = s_st.hidden = false;
    static char about[sizeof(s_about)];
    strlcpy(about, about_now() ? s_about : "", sizeof(about));
    const ve_mode_t mode = about[0] ? VE_ASK : mode_now();
    s_st.mode = mode;
    xSemaphoreGive(s_lock);
    // An answer to a saved question that is shown but not read out yet stays first in the gong list:
    // if the new question gets out, it is read out before, otherwise shown again later.
    s_late_id[0] = 0;
    st_set(VE_RECORDING);
    if (!online()) box_wifi_search_now();
    // Create the file on the card before the pling: that can take some hundred ms (check the card, create
    // the file), afterwards the first words would be missing
    memset(&s_rec_meta, 0, sizeof(s_rec_meta));
    make_uuid(s_rec_meta.id);   // same ID with every attempt: the server does not create a second job
    const time_t now = time(NULL);
    s_rec_meta.recorded_at = now > 1767225600 ? (int64_t)now : 0;   // the clock is set (RTC/NTP)
    s_rec_meta.mode = mode;
    if (mode != VE_DICTATE) strlcpy(s_rec_meta.cut, s_cut, sizeof(s_rec_meta.cut));   // the model never hears of a text: the next question tells it
    s_rec_meta.cut_heard = s_cut_heard;
    strlcpy(s_rec_meta.about, about, sizeof(s_rec_meta.about));
    s_rec_meta.server = cfg_server_id();
    const int64_t t_sd = esp_timer_get_time();
    s_rec_sd = s_rq_ready && rq_rec_begin(&s_rec_meta);   // before the start is complete: RAM only
    if (s_rec_sd) ESP_LOGI(TAG, "recording file created in %d ms", (int)((esp_timer_get_time() - t_sd) / 1000));
    if (!audio_open()) {
        rq_rec_end(false);
        s_rec_sd = false;
        s_rec_meta = before;
        st_error(tr("Audio is in use"));
        return false;
    }
    ESP_LOGI(TAG, "pling %d ms after the press", (int)((esp_timer_get_time() - s_press_at) / 1000));
    play_tone(TONE_PLING);   // from now on the microphone listens
    // Drop the settling of the ADC and the pling itself (~250 ms)
    for (int i = 0; i < 25; i++) bsp_extra_i2s_read(chunk, sizeof(chunk), NULL, 1000);
    size_t total = 0;   // 16 kHz samples in total (maybe more on the card than in RAM)
    bool cancel = false;
    int mic_errors = 0;
    for (;;) {
        EventBits_t b = xEventGroupGetBits(s_ev);
        if (b & EV_CANCEL) {
            cancel = true;
            break;
        }
        if (b & (EV_STOP | EV_START)) {
            xEventGroupClearBits(s_ev, EV_STOP | EV_START);
            break;
        }
        size_t got = 0;
        if (bsp_extra_i2s_read(chunk, sizeof(chunk), &got, 1000) != ESP_OK) {
            if (++mic_errors > 100) break;   // microphone on strike: send what is there instead of "listening" forever
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        mic_errors = 0;
        size_t frames = got / (sizeof(int16_t) * SLOTS);
        int peak = 0, k = 0;
        for (size_t f = 0; f < frames; f++) {
            int v = ((int)chunk[f * SLOTS + 0] + (int)chunk[f * SLOTS + 2]) / 2;
            k += ds_push(v, out16 + k);
            if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
        rec_store(out16, k);
        total += (size_t)k;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_st.rec_ms = (uint32_t)(total / (RQ_RATE / 1000));   // total * 1000 would overflow after 4.5 minutes
        s_st.level = peak * 100 / 12000 > 100 ? 100 : peak * 100 / 12000;
        s_st.seq++;
        xSemaphoreGive(s_lock);
        const size_t max = (size_t)RQ_RATE * (s_rec_sd ? MAX_REC_SD_S : MAX_REC_S);
        if (total >= max) break;   // maximum length: send by itself
    }
    if (!cancel) {
        int k = ds_flush(out16);
        rec_store(out16, k);
        total += (size_t)k;
    }
    if (cancel || total / (RQ_RATE / 1000) < MIN_REC_MS) {
        rq_rec_end(false);
        s_rec_sd = false;
        s_rec_meta = before;
        if (cancel) return false;
        s_too_short = true;
        play_tone(TONE_TOCK);
        st_error(tr("Too short"));
        return false;
    }
    s_resend_live = false;   // new question: an older waiting recording is not the last one any more
    s_rec_end = esp_timer_get_time();
    play_tone(TONE_PLONG);   // end of the recording (also without Wi-Fi: then the display says "saved")
    s_rec_sd = s_rec_sd ? rq_rec_end(true) : rq_rec_rescue(s_pcm_len);   // rescue: the card has failed on the way
    s_rec_meta.samples = (uint32_t)(s_rec_sd ? total : s_pcm_len);
    s_card_tried = false;
    if (s_rec_sd) {
        if (s_rec_meta.cut[0]) s_cut[0] = 0;   // the note is in the file now and goes to the server with it
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_st.queued = rq_count();
        xSemaphoreGive(s_lock);
    }
    ESP_LOGI(TAG, "recording %lu ms%s", (unsigned long)(total / (RQ_RATE / 1000)),
             s_rec_sd ? ", on the microSD" : " (RAM only)");
    return true;
}

static void wav_header(uint8_t *h, uint32_t samples, uint32_t rate)
{
    uint32_t data = samples * 2, riff = 36 + data, byte_rate = rate * 2;
    memcpy(h, "RIFF", 4);
    memcpy(h + 4, &riff, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    uint32_t fmt_len = 16;
    uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
    memcpy(h + 16, &fmt_len, 4);
    memcpy(h + 20, &pcm, 2);
    memcpy(h + 22, &ch, 2);
    memcpy(h + 24, &rate, 4);
    memcpy(h + 28, &byte_rate, 4);
    memcpy(h + 32, &align, 2);
    memcpy(h + 34, &bits, 2);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &data, 4);
}

// ------------------------------------------------------------------ HTTP
// Everything the engine waits for runs in small pieces: so a key press works at once in every phase, and
// not only when connection, upload or download are done or have failed after many seconds.
// breakable = stop on a key press.
#define HTTP_SLICE_MS 250                // a piece waits at most this long
#define HTTP_STALL_US (5LL * 1000000)    // without progress for this long, connect again

static esp_http_client_handle_t http_new(const char *url, int method)
{
    esp_http_client_config_t cfg = {.url = url, .method = method, .timeout_ms = 1000, .buffer_size = 4096,
                                    .buffer_size_tx = 2048};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;   // that is no address
    char auth[160];
    snprintf(auth, sizeof(auth), "Bearer %s", box_token());
    // Another server, which is only looked for (answers), must not see it
    const size_t n = strlen(box_server_url());
    if (strncmp(url, box_server_url(), n) == 0 && url[n] == '/') esp_http_client_set_header(c, "Authorization", auth);
    return c;
}

// Connect with growing attempts (1, 2, 4 s): if the first packet got lost, a new attempt is faster than
// waiting. First the probe, which can be stopped, then the real connection: that one blocks, but is done at once
// after the probe. From then on HTTP_SLICE_MS counts for every read and write.
static bool http_open(esp_http_client_handle_t c, int len, int budget_ms, bool breakable)
{
    const int64_t end = esp_timer_get_time() + (int64_t)budget_ms * 1000;
    for (int ms = 1000;; ms = ms < 4000 ? ms * 2 : 4000) {
        const int left = (int)((end - esp_timer_get_time()) / 1000);
        if (left <= 0) return false;
        const probe_t p = net_probe(box_server_url(), ms < left ? ms : left, breakable ? cut_off : NULL);
        if (p == PROBE_TIMEOUT) continue;
        // Refused at once (no Wi-Fi, service restarting): the caller decides when to try again
        if (p != PROBE_OK || (breakable && cut_off())) return false;
        esp_http_client_set_timeout_ms(c, 1000);
        if (esp_http_client_open(c, len) == ESP_OK) {
            esp_http_client_set_timeout_ms(c, HTTP_SLICE_MS);
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// false = connection lost, stuck for too long or key pressed
static bool http_send(esp_http_client_handle_t c, const char *data, size_t len, bool breakable)
{
    int64_t last = esp_timer_get_time();
    while (len) {
        if (breakable && cut_off()) return false;
        // 0 = no room in the send buffer in this piece, nothing got out (if there is room, 8 KB always fit completely)
        const int w = esp_http_client_write(c, data, (int)len);
        if (w < 0) return false;
        if (w > 0) {
            data += w;
            len -= (size_t)w;
            last = esp_timer_get_time();
        } else if (esp_timer_get_time() - last > HTTP_STALL_US) {
            return false;
        }
    }
    return true;
}

// Wait for the answer. HTTP status, 0 = no answer (in time) or key pressed
static int http_status(esp_http_client_handle_t c, int budget_ms, bool breakable)
{
    const int64_t end = esp_timer_get_time() + (int64_t)budget_ms * 1000;
    int64_t r;
    while ((r = esp_http_client_fetch_headers(c)) == -ESP_ERR_HTTP_EAGAIN) {
        if ((breakable && cut_off()) || esp_timer_get_time() > end) return 0;
    }
    const int st = r < 0 ? 0 : esp_http_client_get_status_code(c);
    return st > 0 ? st : 0;
}

// Read the whole answer, ends with 0. Length, -1 = incomplete, too long or key pressed
static int http_body(esp_http_client_handle_t c, char *buf, int cap, bool breakable)
{
    int n = 0;
    int64_t last = esp_timer_get_time();
    while (n < cap - 1) {
        const int r = esp_http_client_read(c, buf + n, cap - 1 - n);
        if (r > 0) {
            n += r;
            last = esp_timer_get_time();
        } else if (r != -ESP_ERR_HTTP_EAGAIN) {
            break;   // done or connection lost
        }
        if (breakable && cut_off()) return -1;
        if (esp_timer_get_time() - last > HTTP_STALL_US) return -1;
    }
    buf[n] = 0;
    if (!esp_http_client_is_complete_data_received(c)) {
        ESP_LOGW(TAG, "answer incomplete (%d bytes)", n);
        return -1;
    }
    return n;
}

// GET with its answer. Status like http_status, with 200 the text is in buf
static int http_ask(int method, const char *url, char *buf, int cap, int open_ms, int wait_ms)
{
    esp_http_client_handle_t c = http_new(url, method);
    if (!c) return 0;
    int status = 0;
    if (http_open(c, 0, open_ms, true)) {
        status = http_status(c, wait_ms, true);
        if (status == 200 && http_body(c, buf, cap, true) <= 0) status = 0;
    }
    esp_http_client_cleanup(c);
    return status;
}
static int http_get(const char *url, char *buf, int cap, int open_ms, int wait_ms)
{
    return http_ask(HTTP_METHOD_GET, url, buf, cap, open_ms, wait_ms);
}

// Loads a sound file from the server completely into PSRAM (a part of an answer is mostly below 100 KB).
// It is only played afterwards: so nothing stutters when the Wi-Fi is slow for a moment.
// If nothing comes for 5 s (Wi-Fi stuck) or no answer at all, the connection is made again and loading goes on
// where it stopped, with Range (up to 5 attempts, at most 45 s together); half a part is never
// played. *refused: the server has answered but does not have the part.
static uint8_t *download(const char *url, const char *format, size_t *len, bool *refused)
{
    char full[320];
    snprintf(full, sizeof(full), "%s%sformat=%s", url, strchr(url, '?') ? "&" : "?", format);
    uint8_t *buf = NULL;
    size_t cap = 0, n = 0;
    int64_t cl = -1, t0 = esp_timer_get_time();
    bool done = false;
    *refused = false;
    for (int attempt = 0; attempt < 5 && !done && !cut_off() && esp_timer_get_time() - t0 < 45LL * 1000000; attempt++) {
        esp_http_client_handle_t c = http_new(full, HTTP_METHOD_GET);
        if (!c) {   // another attempt does not make it an address: go on with the next part
            *refused = true;
            break;
        }
        char range[40];
        if (n > 0) {
            snprintf(range, sizeof(range), "bytes=%u-", (unsigned)n);
            esp_http_client_set_header(c, "Range", range);
        }
        if (!http_open(c, 0, 8000, true)) {
            ESP_LOGW(TAG, "part: connection failed (attempt %d)", attempt + 1);
            esp_http_client_cleanup(c);
            pause_ms(500);
            continue;
        }
        const int status = http_status(c, 8000, true);
        if (status == 0) {   // the answer did not come in time (slow Wi-Fi): try again, do not give up
            ESP_LOGW(TAG, "part: no answer (attempt %d)", attempt + 1);
            esp_http_client_cleanup(c);
            continue;
        }
        const int64_t got = esp_http_client_get_content_length(c);
        if (n == 0) {
            ESP_LOGI(TAG, "part: HTTP %d, length %lld", status, (long long)got);
            if (status != 200) {
                *refused = true;
                esp_http_client_cleanup(c);
                break;
            }
            cl = got;
            cap = cl > 0 ? (size_t)cl : 512 * 1024;
            if (cap > 6 * 1024 * 1024) cap = 6 * 1024 * 1024;
            free(buf);   // from the previous attempt, which broke before the first byte
            buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
        } else {
            ESP_LOGW(TAG, "part: going on from %u, HTTP %d", (unsigned)n, status);
            if (status == 200) n = 0;            // the server cannot do Range: from the beginning
            else if (status != 206) { esp_http_client_cleanup(c); break; }
        }
        int64_t last = esp_timer_get_time();
        while (buf && !cut_off()) {
            if (cl > 0 && n >= (size_t)cl) { done = true; break; }   // all there
            if (n == cap) {                                          // without Content-Length: let it grow
                uint8_t *nb = heap_caps_realloc(buf, cap * 2, MALLOC_CAP_SPIRAM);
                if (!nb) break;
                buf = nb;
                cap *= 2;
            }
            size_t want = cap - n > 16384 ? 16384 : cap - n;
            int r = esp_http_client_read(c, (char *)buf + n, (int)want);
            if (r > 0) {
                n += r;
                last = esp_timer_get_time();
                continue;
            }
            if (r != -ESP_ERR_HTTP_EAGAIN) {   // end or connection lost
                done = cl <= 0 && r == 0 && esp_http_client_is_complete_data_received(c);
                break;
            }
            if (esp_timer_get_time() - last > HTTP_STALL_US) break;   // stuck: connect again
        }
        esp_http_client_cleanup(c);
        if (!buf) break;
    }
    ESP_LOGI(TAG, "part: %u of %lld bytes in %d ms", (unsigned)n, (long long)cl,
             (int)((esp_timer_get_time() - t0) / 1000));
    if (buf && (!done || n < 44 || cut_off())) {
        free(buf);
        buf = NULL;
    }
    *len = n;
    return buf;
}

static volatile int s_play_level;   // only for the wave on the screen

int ve_play_level(void) { return s_st.state == VE_SPEAKING && !s_st.paused ? s_play_level : 0; }

static void play_out(const int16_t *out, int frames)   // stereo
{
    int peak = 0;
    for (int i = 0; i < frames * 2; i += 8) {   // every fourth is enough
        const int v = out[i] < 0 ? -out[i] : out[i];
        if (v > peak) peak = v;
    }
    s_play_level = peak * 100 / 16000 > 100 ? 100 : peak * 100 / 16000;
    bsp_extra_i2s_write((void *)out, (size_t)frames * 2 * sizeof(int16_t), NULL, 1000);
}

// Plays 16-bit PCM (mono/stereo, any rate) as 24 kHz stereo (linear conversion)
static void output_pcm(const int16_t *in, size_t frames, int ch, uint32_t rate)
{
    static int16_t out[2400 * 2];
    if (rate == RATE) {   // Normal case (Pocket TTS delivers 24 kHz): only double it to stereo, do not lose a sample
        size_t i = 0;
        while (i < frames && !stop_sound()) {
            int o = 0;
            for (; o < 2400 && i < frames; o++, i++) {
                int16_t v = ch == 2 ? (int16_t)((in[i * 2] + in[i * 2 + 1]) / 2) : in[i];
                out[o * 2] = v;
                out[o * 2 + 1] = v;
            }
            play_out(out, o);
        }
        return;
    }
    const uint32_t step = (uint32_t)(((uint64_t)rate << 16) / RATE);   // 16.16 fixed point
    uint64_t pos = 0;
    while (!stop_sound()) {
        int o = 0;
        while (o < 2400 && (pos >> 16) + 1 < frames) {
            size_t i = pos >> 16;
            uint32_t frac = pos & 0xFFFF;
            int a = ch == 2 ? (in[i * 2] + in[i * 2 + 1]) / 2 : in[i];
            int b = ch == 2 ? (in[(i + 1) * 2] + in[(i + 1) * 2 + 1]) / 2 : in[i + 1];
            int16_t v = (int16_t)(a + (((b - a) * (int32_t)frac) >> 16));
            out[o * 2] = v;
            out[o * 2 + 1] = v;
            o++;
            pos += step;
        }
        if (!o) break;
        play_out(out, o);
    }
}

static void output_silence(void)
{
    static int16_t zero[1200 * 2];   // 50 ms, so that the end is not cut off
    s_play_level = 0;
    bsp_extra_i2s_write(zero, sizeof(zero), NULL, 1000);
}

// Decodes an MP3 (completely in memory) and plays it
static bool play_mp3(const uint8_t *mp3, size_t len)
{
    // skip the ID3v2 header
    if (len > 10 && memcmp(mp3, "ID3", 3) == 0) {
        size_t tag = 10 + ((mp3[6] & 0x7F) << 21 | (mp3[7] & 0x7F) << 14 | (mp3[8] & 0x7F) << 7 | (mp3[9] & 0x7F));
        if (tag >= len) return false;
        mp3 += tag;
        len -= tag;
    }
    esp_audio_simple_dec_cfg_t cfg = {.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3};
    esp_audio_simple_dec_handle_t dec = NULL;
    if (esp_audio_simple_dec_open(&cfg, &dec) != ESP_AUDIO_ERR_OK) return false;
    const size_t pcm_cap = 4608 * 2;   // an MP3 frame: at most 1152 samples x 2 channels x 2 bytes (with spare)
    int16_t *pcm = heap_caps_malloc(pcm_cap, MALLOC_CAP_SPIRAM);
    bool ok = pcm && audio_open();
    esp_audio_simple_dec_info_t info = {0};
    esp_audio_simple_dec_raw_t raw = {.buffer = (uint8_t *)mp3, .len = len, .eos = true};
    int empty = 0;
    while (ok && raw.len && !stop_sound()) {
        esp_audio_simple_dec_out_t out = {.buffer = (uint8_t *)pcm, .len = pcm_cap};
        raw.consumed = 0;
        esp_audio_err_t r = esp_audio_simple_dec_process(dec, &raw, &out);
        if (r == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {   // output buffer too small: make it bigger
            int16_t *bigger = heap_caps_realloc(pcm, out.needed_size, MALLOC_CAP_SPIRAM);
            if (!bigger) break;
            pcm = bigger;
            continue;
        }
        if (r != ESP_AUDIO_ERR_OK || raw.consumed > raw.len || (!raw.consumed && !out.decoded_size)) {
            ESP_LOGW(TAG, "MP3 decoder stops (%d)", r);
            break;
        }
        raw.buffer += raw.consumed;
        raw.len -= raw.consumed;
        if (!out.decoded_size) {
            if (++empty > 64) break;
            continue;
        }
        empty = 0;
        if (!info.sample_rate &&
            (esp_audio_simple_dec_get_info(dec, &info) != ESP_AUDIO_ERR_OK || !info.sample_rate ||
             info.bits_per_sample != 16 || (info.channel != 1 && info.channel != 2))) {
            ok = false;
            break;
        }
        output_pcm(pcm, out.decoded_size / (info.channel * 2), info.channel, info.sample_rate);
    }
    if (ok && !stop_sound()) output_silence();
    esp_audio_simple_dec_close(dec);
    free(pcm);
    return ok;
}

// Plays a WAV (16 bit, mono/stereo, any rate) as 24 kHz stereo
static bool play_wav(const uint8_t *wav, size_t len)
{
    uint16_t ch, bits;
    uint32_t rate;
    memcpy(&ch, wav + 22, 2);
    memcpy(&rate, wav + 24, 4);
    memcpy(&bits, wav + 34, 2);
    if (ch < 1 || ch > 2 || bits != 16 || rate < 8000) return false;
    // find the "data" block (mostly at 36, but may be elsewhere)
    size_t off = 12;
    const uint8_t *pcm = NULL;
    size_t pcm_len = 0;
    while (off + 8 <= len) {
        uint32_t sz;
        memcpy(&sz, wav + off + 4, 4);
        if (memcmp(wav + off, "data", 4) == 0) {
            pcm = wav + off + 8;
            pcm_len = len - off - 8;
            if (sz < pcm_len) pcm_len = sz;
            break;
        }
        if (sz > len - off - 8) break;   // broken, and close to 4 GB it would go round in circles
        off += 8 + sz + (sz & 1);
    }
    if (!pcm || !audio_open()) return false;
    output_pcm((const int16_t *)pcm, pcm_len / (ch * 2), ch, rate);
    output_silence();
    return true;
}

// Two-tone gong (about 0.7 s): announces an answer if the box was dark
static void play_gong(void)
{
    if (!audio_open()) return;
    VE_TRACE("gong");
    const int n = RATE * 7 / 10;
    int16_t *pcm = heap_caps_malloc(n * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!pcm) return;
    for (int i = 0; i < n; i++) {
        float t = (float)i / RATE, v = 0;
        v += 0.30f * sinf(2 * (float)M_PI * 880.0f * t) * expf(-t * 6.0f);              // high tone
        if (t >= 0.22f) {
            float u = t - 0.22f;
            v += 0.30f * sinf(2 * (float)M_PI * 659.3f * u) * expf(-u * 5.0f);          // lower tone
        }
        if (i < 48) v *= i / 48.0f;   // no click at the beginning
        pcm[i] = (int16_t)(v * 32767);
    }
    output_pcm(pcm, n, 1, RATE);
    output_silence();
    free(pcm);
}

// ------------------------------------------------------------------ battery almost empty
// Say it once per discharge, right after an answer: then somebody is surely listening. The symbol alone was not
// noticed with a dark display. Kept in NVS: otherwise it would come again after every deep sleep.
static bool s_bat_told;

static void bat_told(bool told)
{
    if (s_bat_told == told) return;
    s_bat_told = told;
    nvs_handle_t h;
    if (nvs_open("voice", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "battold", told);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void battery_check(void)
{
    int pct = -1, mv = 0;
    bool charging = false;
    if (!box_battery_get(&pct, &mv, &charging) || pct < 0) return;
    if (charging || pct >= BAT_OK_PCT) bat_told(false);
    // Once low, it stays low until charging: under load the value goes up and down by some percent
    const bool low = !charging && (pct <= BAT_LOW_PCT || (s_st.bat_low && pct < BAT_OK_PCT));
    if (low == s_st.bat_low) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.bat_low = low;
    s_st.seq++;
    xSemaphoreGive(s_lock);
}

// After an answer that was read out completely. When muted only as text (voice app), it is said after unmuting.
static void battery_tell(void)
{
    battery_check();
    if (!s_st.bat_low || s_bat_told || s_st.muted || interrupted()) return;
    VE_TRACE("battery");
    const bool ok = strcmp(cfg_lang(), "de") == 0 ? play_mp3(CLIP_BATTERY_DE, sizeof(CLIP_BATTERY_DE))
                                                  : play_mp3(CLIP_BATTERY_EN, sizeof(CLIP_BATTERY_EN));
    audio_close();
    if (!ok || interrupted() || s_st.muted) return;   // not heard to the end: once more after the next answer
    ESP_LOGI(TAG, "battery almost empty: announced");
    bat_told(true);
}

// ------------------------------------------------------------------ loading ahead

#define ANSWER_CAP (64 * 1024)   // question and answer of a long recording (8 KB were not enough: it waited forever)

static int next_get(const char *job_id, int after, char *buf)
{
    char url[200];
    // Long poll: the server answers as soon as there is something, after NEXT_WAIT_S at the latest
    snprintf(url, sizeof(url), "%s/api/jobs/%s/next?after=%d&wait=%d", box_server_url(), job_id, after, NEXT_WAIT_S);
    return http_get(url, buf, ANSWER_CAP, 10000, NEXT_LOST_MS);
}

static void ahead_load(void)
{
    s_ahead.buf = heap_caps_malloc(ANSWER_CAP, MALLOC_CAP_SPIRAM);
    if (!s_ahead.buf) return;
    while (!cut_off()) {
        s_ahead.status = next_get(s_ahead.job, s_ahead.after, s_ahead.buf);
        if (s_ahead.status == 200) {
            cJSON *j = cJSON_Parse(s_ahead.buf);
            const char *ready = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ready"));
            const char *more = cJSON_GetStringValue(cJSON_GetObjectItem(j, "more"));
            const char *url = cJSON_GetStringValue(cJSON_GetObjectItem(j, "url"));
            const bool is_ready = ready && strcmp(ready, "yes") == 0, has_more = more && strcmp(more, "yes") == 0;
            bool refused = false;
            if (is_ready && url && *url && !s_st.muted) s_ahead.data = download(url, "mp3", &s_ahead.len, &refused);
            const bool lost = is_ready && !s_ahead.data && !refused && !s_st.muted;
            cJSON_Delete(j);
            if (!lost && (is_ready || !has_more)) return;
        } else if (s_ahead.status) {
            return;   // the engine knows what to do with it
        }
        if (s_ahead.wanted) return;
        pause_ms(s_ahead.status == 200 ? 100 : 1000);
    }
}

static void ahead_free(void)   // under s_lock
{
    free(s_ahead.buf);
    free(s_ahead.data);
    s_ahead.buf = NULL;
    s_ahead.data = NULL;
    s_ahead.drop = false;
    s_ahead.state = AHEAD_IDLE;
}

static void ahead_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (s_ahead.state != AHEAD_LOADING) continue;
        ahead_load();
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_ahead.drop) ahead_free();
        else s_ahead.state = AHEAD_DONE;
        xSemaphoreGive(s_lock);
    }
}

// Never waits: if the task is still busy with something given up, the part is loaded afterwards as without it
static void ahead_start(const char *job_id, int after)
{
    if (!s_ahead_task || s_ahead.state != AHEAD_IDLE) return;
    strlcpy(s_ahead.job, job_id, sizeof(s_ahead.job));
    s_ahead.after = after;
    s_ahead.status = 0;
    s_ahead.wanted = false;
    s_ahead.state = AHEAD_LOADING;
    xTaskNotifyGive(s_ahead_task);
}

static void ahead_drop(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_ahead.state == AHEAD_DONE) ahead_free();
    else if (s_ahead.state == AHEAD_LOADING) s_ahead.drop = true;
    xSemaphoreGive(s_lock);
}

static bool ahead_is(const char *job_id, int after)
{
    return s_ahead.state != AHEAD_IDLE && !s_ahead.drop && s_ahead.after == after && strcmp(s_ahead.job, job_id) == 0;
}

// The message about the part after this one, and its sound if that is there too (the caller frees it)
static int next_part(const char *job_id, int after, char *buf, uint8_t **data, size_t *len)
{
    *data = NULL;
    if (!ahead_is(job_id, after)) {
        ahead_drop();
        return next_get(job_id, after, buf);
    }
    s_ahead.wanted = true;
    while (s_ahead.state == AHEAD_LOADING && !interrupted()) vTaskDelay(pdMS_TO_TICKS(20));
    int status = 0;
    if (s_ahead.state == AHEAD_DONE && s_ahead.buf) {
        status = s_ahead.status;
        if (status == 200) strlcpy(buf, s_ahead.buf, ANSWER_CAP);
        *data = s_ahead.data;
        *len = s_ahead.len;
        s_ahead.data = NULL;
    }
    ahead_drop();
    return status;
}

// PART_LOST = did not arrive (again later), PART_BROKEN = the server does not have it or it is broken
typedef enum { PART_PLAYED, PART_LOST, PART_BROKEN } part_result_t;

// *gong: sound it right before the answer, not before the download, which may take a minute. Afterwards false if it has
// data: the sound if it has been loaded ahead (freed here). next_of: load the part after number `part` of this job meanwhile
static part_result_t play_url(const char *url, bool *gong, uint8_t *data, size_t len, const char *next_of, int part)
{
    if (!data) {
        int64_t t0 = esp_timer_get_time();
        bool refused;
        data = download(url, "mp3", &len, &refused);   // MP3: ~10x smaller than WAV
        if (!data) return refused ? PART_BROKEN : PART_LOST;
        ESP_LOGI(TAG, "part loaded: %u KB in %d ms", (unsigned)(len / 1024), (int)((esp_timer_get_time() - t0) / 1000));
    }
    if (next_of) ahead_start(next_of, part);
    if (*gong) play_gong();
    *gong = false;
    VE_TRACE("play:%s", strrchr(url, '=') ? strrchr(url, '=') + 1 : url);
    bool ok = memcmp(data, "RIFF", 4) == 0 ? play_wav(data, len) : play_mp3(data, len);
    free(data);
    return ok ? PART_PLAYED : PART_BROKEN;
}

// ------------------------------------------------------------------ Server

static void make_uuid(char *out)
{
    uint8_t b[16];
    esp_fill_random(b, sizeof(b));
    b[6] = (b[6] & 0x0F) | 0x40;
    b[8] = (b[8] & 0x3F) | 0x80;
    sprintf(out, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3],
            b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

static bool online(void)
{
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    return sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && ip.ip.addr;
}

// Wi-Fi is up and the server can be reached the right way: away from home only with the tunnel, otherwise token
// and recording would go to a stranger's device if the network there uses the same addresses as at home.
static bool network_up(void) { return box_server_path() && online(); }
bool ve_online(void) { return network_up(); }

// Short probe before a saved recording is visibly ("sending ...") sent late
static bool server_reachable(void)
{
    char url[160], buf[512];
    snprintf(url, sizeof(url), "%s/health", box_server_url());
    return http_get(url, buf, sizeof(buf), 3000, 3000) == 200;
}

// After an early start from deep sleep the recording is done before the Wi-Fi is up: wait up to 15 s.
// Use the time to put it onto the card, so that it can go out as soon as there is an address. Only if the card is
// not ready by 5.5 s of uptime, go without it.
static bool rec_to_card(void);
static bool wait_network(void)
{
    int64_t until = esp_timer_get_time() + 15000000LL;
    if (!online()) box_wifi_search_now();
    for (;;) {
        rec_to_card();
        if ((s_board_ready || esp_timer_get_time() > 5500000LL) && network_up()) {
            // Woken by the talk key, the engine asked for this before Wi-Fi was running, and it had no effect:
            // the first upload then went out with power saving on
            wifi_ps(WIFI_PS_NONE);
            return true;
        }
        if (esp_timer_get_time() > until || interrupted()) return false;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// Who was speaking? The server sorts every recording while it is uploaded ("who"): owner, short = too short
// to check, otherwise a stranger (kids mode or refused). After a stranger's voice the owner's waiting answers are
// neither shown nor read out until the owner speaks again. In NVS: off/on does not lift it.
// "unclear" (too short, e.g. pressed by accident) and "short" say nothing about the voice and change nothing.
// A recording that has waited on the card does not say who is here now: a stranger's voice in it holds nothing back.
static bool s_foreign;
bool ve_stranger(void) { return s_foreign; }
static bool s_up_foreign;                // last recording

static void held_set(int n)
{
    if (s_st.held == n) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.held = n;
    s_st.seq++;
    xSemaphoreGive(s_lock);
}

// Has it waited so long that nobody stands there for the answer any more? The server draws the line at the same point
// (LATE_AFTER_S). Without a clock nobody knows: then it counts as just asked.
static bool is_old(const rq_item_t *m) { return m->recorded_at > 0 && time(NULL) - m->recorded_at >= 120; }

static void who_update(const char *who, bool old)
{
    const bool owner = who && strcmp(who, "owner") == 0;
    const bool unsure = who && (strcmp(who, "short") == 0 || strcmp(who, "unclear") == 0);
    s_up_foreign = !owner && !unsure;   // not given: a stranger, to be safe
    if (unsure || s_foreign == s_up_foreign || (old && s_up_foreign)) return;
    s_foreign = s_up_foreign;
    if (!s_foreign) held_set(0);   // The owner is back and gets them read out now
    nvs_handle_t h;
    if (nvs_open("voice", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, nkey("foreign"), s_foreign);
        nvs_commit(h);
        nvs_close(h);
    }
}

// Sent completely, but no answer came (key pressed, Wi-Fi gone): perhaps the server has it. Also after deep sleep.
static RTC_DATA_ATTR char s_no_receipt[40];

// Ask for this recording before it is sent once more: a minute of it takes as long again through the hotspot of a phone.
// Job ID and "created" like upload(). false = not there, or nobody answers: send it.
static bool already_there(const char *rec, bool old, char *job_id, char *created)
{
    char url[200];
    if (snprintf(url, sizeof(url), "%s/api/jobs/%s", box_server_url(), rec) >= (int)sizeof(url)) return false;
    const int cap = 64 * 1024;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    bool there = false;
    // It may have arrived only just now: until the voice is checked, nobody knows whose answer this is
    for (int i = 0; buf && !there && i < 4 && !interrupted(); i++) {
        if (i) pause_ms(500);
        if (http_get(url, buf, cap, 3000, 5000) != 200) break;
        cJSON *j = cJSON_Parse(buf);
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(j, "id"));
        const char *cr = cJSON_GetStringValue(cJSON_GetObjectItem(j, "created"));
        const char *who = cJSON_GetStringValue(cJSON_GetObjectItem(j, "who"));
        if (id && who) {
            strlcpy(job_id, id, 40);
            strlcpy(created, cr ? cr : "", 40);
            who_update(who, old);
            there = true;
        }
        cJSON_Delete(j);
    }
    free(buf);
    ESP_LOGI(TAG, "recording %s sent before without a receipt: %s", rec, there ? "the server has it" : "send it again");
    return there;
}

// "Connect me to the Mac": the server that is asked knows the others by name and place only, not their addresses
static void servers_field(char *out, size_t size, const char *boundary)
{
    static const char *const PLACE[PLACES] = {[PLACE_OTHER] = "", [PLACE_HOME] = "home", [PLACE_WORK] = "work", [PLACE_CLOUD] = "cloud"};
    if (!cfg_server_at(1, NULL)) return;   // nothing to choose
    cJSON *list = cJSON_CreateArray();
    int id;
    const cfg_server_t *s;
    for (int i = 0; (s = cfg_server_at(i, &id)); i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", id);
        cJSON_AddStringToObject(o, "name", s->name);
        cJSON_AddStringToObject(o, "place", PLACE[cfg_server_place(id)]);
        if (id == cfg_server_id()) cJSON_AddTrueToObject(o, "on");
        cJSON_AddItemToArray(list, o);
    }
    char *text = cJSON_PrintUnformatted(list);
    cJSON_Delete(list);
    // All of it or nothing: half a field would spoil the whole question
    if (text && snprintf(out, size, "--%s\r\nContent-Disposition: form-data; name=\"servers\"\r\n\r\n%s\r\n", boundary, text) >= (int)size) out[0] = 0;
    free(text);
}

// Uploads a recording, returns job ID and "created". from_file: from the queue (rq_open before),
// otherwise from RAM (s_pcm). m: ID, time of the recording, note about an interruption, length.
// *refused: the server refuses it for good (empty, too big), another attempt does not help.
static const char *s_refused;        // why
static char *s_text;   // what the last dictation has become, as long as an answer. In PSRAM: 4 KB of internal memory are missing at the start
static bool s_inserted;              // and it stands where the cursor is on a computer
static bool s_changed;               // it was about a text that stands there already
#define DICTATE_WAIT_MS 120000       // the answer is the text: it is written down and corrected meanwhile

static bool upload(char *job_id, char *created, const rq_item_t *m, bool from_file, bool *refused)
{
    *refused = false;
    s_refused = tr("Recording not accepted");
    const bool text = m->mode == VE_DICTATE;
    char url[200];
    // The kids mode has a path of its own: a server that does not know it must not answer as always
    // insert: also where the cursor stands on a computer, but not what was said long ago
    if (text) snprintf(url, sizeof(url), "%s/api/dictate?id=%s&device=%s%s", box_server_url(), m->id, box_device(), is_old(m) ? "" : "&insert=1");
    else snprintf(url, sizeof(url), "%s/api/%sask?wait=0", box_server_url(), m->mode == VE_KIDS ? "kids/" : "");
    int64_t t0 = esp_timer_get_time();
    static const char *B = "----kiste7f3a";
    static char head[1600], extra[900];   // only the voice task sends
    extra[0] = 0;
    int el = 0;
    if (m->cut[0]) {   // interrupted while being read out: the server tells the model what was not heard
        el += snprintf(extra + el, sizeof(extra) - el,
                       "--%s\r\nContent-Disposition: form-data; name=\"interrupted\"\r\n\r\n%s\r\n"
                       "--%s\r\nContent-Disposition: form-data; name=\"heard\"\r\n\r\n%d\r\n",
                       B, m->cut, B, m->cut_heard);
    }
    if (m->about[0]) {
        el += snprintf(extra + el, sizeof(extra) - el,
                       "--%s\r\nContent-Disposition: form-data; name=\"about\"\r\n\r\n%s\r\n", B, m->about);
    }
    if (m->recorded_at > 0) {   // for old recordings the server tells the model when they were made
        el += snprintf(extra + el, sizeof(extra) - el,
                 "--%s\r\nContent-Disposition: form-data; name=\"recorded_at\"\r\n\r\n%lld\r\n", B,
                 (long long)m->recorded_at);
    }
    servers_field(extra + el, sizeof(extra) - el, B);
    int head_len = snprintf(head, sizeof(head),
                            "--%s\r\nContent-Disposition: form-data; name=\"id\"\r\n\r\n%s\r\n"
                            "--%s\r\nContent-Disposition: form-data; name=\"source\"\r\n\r\nbox\r\n"
                            "--%s\r\nContent-Disposition: form-data; name=\"can\"\r\n\r\n4\r\n"   // commands: main/voice_commands.cpp
                            "--%s\r\nContent-Disposition: form-data; name=\"device\"\r\n\r\n%s\r\n%s"
                            "--%s\r\nContent-Disposition: form-data; name=\"audio\"; filename=\"box.wav\"\r\n"
                            "Content-Type: audio/wav\r\n\r\n",
                            B, m->id, B, B, B, box_device(), extra, B);
    char tail[64];
    int tail_len = snprintf(tail, sizeof(tail), "\r\n--%s--\r\n", B);
    if (text) head_len = tail_len = 0;   // only the recording
    const size_t samples = from_file ? m->samples : s_pcm_len;
    uint8_t wav[44];
    wav_header(wav, (uint32_t)samples, RQ_RATE);
    int total = head_len + 44 + (int)(samples * 2) + tail_len;

    esp_http_client_handle_t c = http_new(url, HTTP_METHOD_POST);
    if (!c) return false;
    char ctype[80];
    if (text) strcpy(ctype, "audio/wav");
    else snprintf(ctype, sizeof(ctype), "multipart/form-data; boundary=%s", B);
    esp_http_client_set_header(c, "Content-Type", ctype);
    // If it is on the microSD, a new question may come in between: it gets out right afterwards with the same ID.
    // Only in RAM, the new recording would overwrite it, then the key has to wait.
    const bool brk = from_file;
    bool ok = false;
    char *fbuf = from_file ? heap_caps_malloc(8192, MALLOC_CAP_SPIRAM) : NULL;
    if ((!from_file || fbuf) && http_open(c, total, 10000, brk)) {
        bool sent = http_send(c, head, (size_t)head_len, brk) && http_send(c, (const char *)wav, 44, brk);
        size_t left = samples * 2;
        const char *p = (const char *)s_pcm;
        while (left && sent) {
            size_t want = left > 8192 ? 8192 : left;
            if (from_file) {   // from the card, piece by piece
                sent = rq_read(fbuf, want) == want;
                p = fbuf;
            }
            sent = sent && http_send(c, p, want, brk);
            if (!from_file) p += want;
            left -= want;
        }
        sent = sent && http_send(c, tail, (size_t)tail_len, brk);
        if (text && sent && strcmp(m->id, s_rec_meta.id) == 0 && s_st.state == VE_SENDING) st_set(VE_THINKING);
        const int status = !sent ? 0 : text ? http_status(c, DICTATE_WAIT_MS, true) : http_status(c, 10000, brk);
        // Big enough for question and answer: on a repetition the job may already be done
        const int cap = 64 * 1024;
        char *buf = status == 200 ? heap_caps_malloc(cap, MALLOC_CAP_SPIRAM) : NULL;
        const bool body = buf && http_body(c, buf, cap, brk) > 0;
        if (!text && sent && !body && (status == 0 || status == 200)) strlcpy(s_no_receipt, m->id, sizeof(s_no_receipt));
        const int ms = (int)((esp_timer_get_time() - t0) / 1000);
        if (body) {
            ESP_LOGI(TAG, "Upload %u KB in %d ms (HTTP %d)%s", (unsigned)(total / 1024), ms, status,
                     from_file ? " from the microSD" : "");
            cJSON *j = cJSON_Parse(buf);
            const cJSON *id = cJSON_GetObjectItem(j, "id");
            const char *cr = cJSON_GetStringValue(cJSON_GetObjectItem(j, "created"));
            const char *said = cJSON_GetStringValue(cJSON_GetObjectItem(j, "text"));
            if (text) {
                text_copy(s_text, said ? said : "", sizeof(s_st.answer));
                const char *there = cJSON_GetStringValue(cJSON_GetObjectItem(j, "inserted"));
                s_inserted = there && there[0];
                const char *change = cJSON_GetStringValue(cJSON_GetObjectItem(j, "change"));
                s_changed = change && change[0];
                ok = said != NULL;
            } else if (cJSON_IsString(id)) {
                strlcpy(job_id, id->valuestring, 40);
                strlcpy(created, cr ? cr : "", 40);
                who_update(cJSON_GetStringValue(cJSON_GetObjectItem(j, "who")), is_old(m));
                ok = true;
            }
            cJSON_Delete(j);
        } else if (text && sent && !status && interrupted()) {
            ok = true;   // the server has all of it and goes on: the text will be in the list, and the key is free
            ESP_LOGI(TAG, "dictation %s: not waited for", m->id);
        } else {
            const bool old = status == 404 && m->mode != VE_ASK;
            if (old) s_refused = tr("The server needs an update for that");
            if (status == 409) s_refused = tr("The kids mode is not set up on the server");
            *refused = old || status == 400 || status == 409 || status == 413 || status == 422;
            ESP_LOGW(TAG, "upload %s after %d ms (HTTP %d)", brk && interrupted() ? "interrupted" : "broken off", ms,
                     status);
        }
        free(buf);
    } else {
        ESP_LOGW(TAG, "upload: no connection after %d ms", (int)((esp_timer_get_time() - t0) / 1000));
    }
    free(fbuf);
    esp_http_client_cleanup(c);
    return ok;
}

typedef enum { SR_SENT, SR_FAILED, SR_REFUSED } sr_result_t;

// Upload a recording with up to 3 attempts. From the queue: delete it there afterwards; if the server refuses it
// for good, it is put aside, otherwise nothing behind it would ever get through.
static sr_result_t send_recording(char *job, char *created, const rq_item_t *m, bool from_file)
{
    bool sent = false, refused = false;
    for (int attempt = 0; attempt < 3 && !sent && !refused && !interrupted(); attempt++) {
        if (attempt) {
            if (from_file) pause_ms(1000); else vTaskDelay(pdMS_TO_TICKS(1000));
        }
        if (strcmp(s_no_receipt, m->id) == 0 && already_there(m->id, is_old(m), job, created)) {
            sent = true;
            break;
        }
        if (from_file) {
            rq_item_t it;
            if (!rq_open(m->id, &it)) return SR_FAILED;
            sent = upload(job, created, &it, true, &refused);
            rq_close();
        } else {
            sent = upload(job, created, m, false, &refused);
        }
    }
    if (sent && strcmp(s_no_receipt, m->id) == 0) s_no_receipt[0] = 0;
    if (sent && from_file) rq_remove(m->id);
    if (refused && from_file && !rq_reject(m->id)) return SR_FAILED;
    return sent ? SR_SENT : refused ? SR_REFUSED : SR_FAILED;
}

typedef enum { FA_DONE, FA_FAILED, FA_INTERRUPTED, FA_GONE, FA_BROKEN } fa_result_t;

// Counts attempts for the same part, also across several fetch_answer
static bool part_give_up(const char *id, int part)
{
    static char last[40];
    static int last_part, n;
    if (strcmp(last, id) != 0 || last_part != part) {
        strlcpy(last, id, sizeof(last));
        last_part = part;
        n = 0;
    }
    if (++n < 3) return false;
    ESP_LOGW(TAG, "part %d of %s does not arrive, going on without it", part, id);
    n = 0;
    return true;
}

// Fetches parts of the answer, shows the text and plays the sound.
// FA_DONE = answer complete (also if the server reports an error, which is then read out),
// FA_INTERRUPTED = stopped by key, FA_FAILED = did not arrive (completely) -> caught up later from *heard,
// FA_GONE = the server does not know the job any more, FA_BROKEN = it is there and answers with an error, again and again.
// start_after: skip parts that were heard. *heard: afterwards the parts heard completely (absolute),
// *while_speaking: with FA_INTERRUPTED, whether pressed while reading out (true) or while waiting (false).
// The server itself answers, but not with what was asked for. 502 to 504 come from something in between: it is not reachable
static bool server_broken(int status) { return status == 200 || (status >= 400 && status != 404 && (status < 502 || status > 504)); }

// What the server wants done after its answer ("volume.down meeting.start"), see ve_take_command
#define COMMAND_FRESH_US (20 * 1000000LL)
static char s_command[112];     // under s_lock
static int64_t s_command_at;

static void command_set(const char *what)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_command, what, sizeof(s_command));
    s_command_at = esp_timer_get_time();
    xSemaphoreGive(s_lock);
}

static bool command_wanted(void)   // a new question counts more
{
    return !ve_recording() && esp_timer_get_time() - s_command_at < COMMAND_FRESH_US;
}

bool ve_command_waiting(void)
{
    return s_command[0] && s_lock && command_wanted() && !ve_in_use();
}

bool ve_take_command(char *out, size_t n)
{
    if (!s_command[0] || !s_lock) return false;
    const bool wanted = command_wanted();
    if (wanted && ve_in_use()) return false;   // still reading out
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const size_t len = strcspn(s_command, " ");
    snprintf(out, n, "%.*s", (int)len, s_command);
    const char *rest = s_command + len + strspn(s_command + len, " ");
    if (wanted) memmove(s_command, rest, strlen(rest) + 1);
    else s_command[0] = 0;   // the others are not wanted any more either
    xSemaphoreGive(s_lock);
    return wanted;
}

static bool s_again;   // the answer is one from before: it does nothing a second time

static fa_result_t fetch_answer(const char *job_id, int start_after, bool *server_error, int *heard,
                                bool *while_speaking)
{
    int after = start_after;
    *server_error = false;
    *heard = start_after;
    *while_speaking = false;
    s_nothing_said = false;
    char *buf = heap_caps_malloc(ANSWER_CAP, MALLOC_CAP_SPIRAM);
    if (!buf) return FA_FAILED;
    fa_result_t res = FA_FAILED;
    // Long answers (the model looks things up first) may take time. Wi-Fi power saving stays off during the whole
    // answer (the caller does that): switching it before every part made downloads hang at the repeater,
    // in power saving mode incoming packets wait for the next DTIM beacon.
    int64_t deadline = esp_timer_get_time() + (int64_t)ANSWER_WAIT_S * 1000000;
    int fails = 0, broken = 0, lost = 0, shown = start_after;
    int64_t last_sound = 0;
    while (esp_timer_get_time() < deadline) {
        if (interrupted()) {
            res = FA_INTERRUPTED;
            break;
        }
        uint8_t *sound;
        size_t sound_len = 0;
        const int status = next_part(job_id, after, buf, &sound, &sound_len);
        if (interrupted()) {
            free(sound);
            continue;   // above: FA_INTERRUPTED
        }
        if (status == 404) {
            res = FA_GONE;
            break;
        }
        cJSON *j = status == 200 ? cJSON_Parse(buf) : NULL;
        if (!j && server_broken(status)) {   // waiting does not help, and every new question would wait as well
            if (++broken >= 5) {
                ESP_LOGW(TAG, "answer %s: the server has an error (HTTP %d), going on without it", job_id, status);
                res = FA_BROKEN;
                break;
            }
            pause_ms(1000);
            continue;
        }
        if (!j) {
            // Wi-Fi gone or the like: keep trying, but not forever, otherwise the box catches up later
            if (++fails > 60) break;
            pause_ms(fails < 10 ? 1000 : 5000);
            continue;
        }
        fails = broken = 0;
        const char *empty = cJSON_GetStringValue(cJSON_GetObjectItem(j, "empty"));
        s_nothing_said = empty && strcmp(empty, "yes") == 0;
        const char *st = cJSON_GetStringValue(cJSON_GetObjectItem(j, "status"));
        const char *transcript = cJSON_GetStringValue(cJSON_GetObjectItem(j, "transcript"));
        const char *ready = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ready"));
        const char *more = cJSON_GetStringValue(cJSON_GetObjectItem(j, "more"));
        const char *purl = cJSON_GetStringValue(cJSON_GetObjectItem(j, "url"));
        const char *text = cJSON_GetStringValue(cJSON_GetObjectItem(j, "text"));
        const cJSON *part = cJSON_GetObjectItem(j, "part");
        if (transcript) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            static char fit[sizeof(s_st.transcript)];
            text_copy(fit, transcript, sizeof(fit));
            if (strcmp(s_st.transcript, fit) != 0) {
                strlcpy(s_st.transcript, fit, sizeof(s_st.transcript));
                s_st.seq++;
            }
            xSemaphoreGive(s_lock);
        }
        bool is_ready = ready && strcmp(ready, "yes") == 0;
        bool has_more = more && strcmp(more, "yes") == 0;
        if (is_ready) {
            after = cJSON_IsNumber(part) ? part->valueint : after + 1;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (text && *text && after > shown) {   // on the second attempt for the same part it is already there
                shown = after;
                if (s_st.answer[0]) strlcat(s_st.answer, "\n", sizeof(s_st.answer));   // one paragraph per part
                strlcat(s_st.answer, text, sizeof(s_st.answer));
                utf8_fit(s_st.answer, sizeof(s_st.answer));
            }
            // Box dark (e.g. waited for long): announce with a gong. Check before VE_SPEAKING,
            // that switches the display on again.
            // Only once per answer, after a longer pause (the model goes on working) once more.
            const bool is_dark = box_power_screen() == BOX_SCREEN_OFF;
            bool gong = s_gong || (is_dark && (!last_sound || esp_timer_get_time() - last_sound > GONG_AGAIN_US));
            s_gong = false;
            if (is_dark) box_power_keep_dark();   // leave it dark: gong + sound are enough, display only on a key press
            s_st.state = VE_SPEAKING;
            s_st.seq++;
            bool muted = s_st.muted, played = muted;
            xSemaphoreGive(s_lock);
            // Muted, it is read: display bright and on for the full time (dimmed, it would go off right afterwards)
            if (muted && !is_dark) box_power_wake();
            if (!muted && purl && *purl) {
                const part_result_t pr = play_url(purl, &gong, sound, sound_len, has_more ? job_id : NULL, after);
                sound = NULL;
                s_gong = gong;   // still to come
                played = pr == PART_PLAYED;
                if (played) last_sound = esp_timer_get_time();
                if (pr == PART_LOST && !interrupted()) {
                    // Do not skip it silently: once more now, otherwise check_missed catches up from here
                    // If it does not come in three attempts (server reachable otherwise), go on without it: it would hold up
                    // all later answers
                    if (++lost < 2 || !part_give_up(job_id, after)) {
                        cJSON_Delete(j);
                        after = *heard;
                        if (lost >= 2) break;
                        st_set(VE_THINKING);
                        continue;
                    }
                }
                lost = 0;
            }
            if (s_fg_pending && box_power_screen() != BOX_SCREEN_OFF && s_fg_cb) {   // woken with PWR
                s_fg_pending = false;
                s_fg_cb();
            }
            if (interrupted()) {
                // This part was not heard to the end. If nothing could be heard yet (part still loading), it counts as
                // waiting: the answer comes after the new question.
                *while_speaking = played || *heard > start_after;
            } else {
                *heard = after;
            }
        }
        free(sound);   // muted meanwhile
        bool failed = st && strcmp(st, "error") == 0;
        char todo[sizeof(s_command)] = "";
        const char *do_it = cJSON_GetStringValue(cJSON_GetObjectItem(j, "do"));
        if (do_it) strlcpy(todo, do_it, sizeof(todo));
        cJSON_Delete(j);
        if (interrupted()) {   // pressed again while reading out
            res = FA_INTERRUPTED;
            break;
        }
        if (!has_more) {   // done, no more parts
            *server_error = failed;
            if (todo[0] && !failed && !s_again) command_set(todo);
            res = FA_DONE;
            break;
        }
        // Interim update read out, go on waiting
        const bool there = ahead_is(job_id, after) && s_ahead.state == AHEAD_DONE;
        if (is_ready && s_st.state == VE_SPEAKING && !there) st_set(VE_THINKING);
    }
    ahead_drop();
    free(buf);
    return res;
}

static void mark_handled(const char *created);

// After FA_INTERRUPTED: while waiting -> read out later; while reading out -> done, the model is told.
// Returns true if the answer stays in or gets into the waiting list.
static bool keep_interrupted(const char *id, const char *created, int heard, bool while_speaking)
{
    if (while_speaking) {
        memset(&s_back, 0, sizeof(s_back));
        strlcpy(s_back.id, id, sizeof(s_back.id));
        strlcpy(s_back.created, created ? created : "", sizeof(s_back.created));
        s_back.after = heard;
        s_back.foreign = s_pending_n && s_pending[0].foreign && strcmp(s_pending[0].id, id) == 0;
        s_back_at = esp_timer_get_time();
        s_back_by[0] = 0;
        strlcpy(s_cut, id, sizeof(s_cut));
        s_cut_heard = heard;
        mark_handled(created);
        return false;
    }
    for (int i = 0; i < s_pending_n; i++) {
        if (strcmp(s_pending[i].id, id) == 0) {
            s_pending[i].after = heard;
            return true;
        }
    }
    if (s_pending_n == PENDING_MAX) {   // full: the oldest drops out
        memmove(&s_pending[0], &s_pending[1], sizeof(pending_t) * (PENDING_MAX - 1));
        s_pending_n--;
    }
    pending_t *p = &s_pending[s_pending_n++];
    strlcpy(p->id, id, sizeof(p->id));
    strlcpy(p->created, created ? created : "", sizeof(p->created));
    p->after = heard;
    p->foreign = false;
    ESP_LOGI(TAG, "answer %s in the waiting list (%d)", id, s_pending_n);
    return true;
}

// Nothing was said after the interruption: put the interrupted answer back to the front, from the part that was not heard
// to the end. False if there is none.
static bool resume_cut(void)
{
    if (!s_back.id[0] || esp_timer_get_time() - s_back_at > RESUME_US) return false;
    if (s_pending_n == PENDING_MAX) s_pending_n--;
    memmove(&s_pending[1], &s_pending[0], sizeof(pending_t) * (size_t)s_pending_n);
    s_pending[0] = s_back;
    s_pending_n++;
    if (strcmp(s_cut, s_back.id) == 0) s_cut[0] = 0;   // not cut short after all
    s_back.id[0] = 0;
    ESP_LOGI(TAG, "nothing was said, the answer goes on after part %d", s_pending[0].after);
    return true;
}

// New in the waiting list; if it is there already, what was heard of it is kept
static void pending_add(const char *id, const char *created)
{
    for (int i = 0; i < s_pending_n; i++) {
        if (strcmp(s_pending[i].id, id) == 0) return;
    }
    keep_interrupted(id, created, 0, false);
}

static void pending_mark_foreign(const char *id)
{
    for (int i = 0; i < s_pending_n; i++) {
        if (strcmp(s_pending[i].id, id) == 0) s_pending[i].foreign = true;
    }
}

static void pending_pop(void)
{
    if (!s_pending_n) return;
    memmove(&s_pending[0], &s_pending[1], sizeof(pending_t) * (PENDING_MAX - 1));
    s_pending_n--;
}

static void pending_remove(const char *id)
{
    int w = 0;
    for (int i = 0; i < s_pending_n; i++) {
        if (strcmp(s_pending[i].id, id) != 0) s_pending[w++] = s_pending[i];
    }
    s_pending_n = w;
}

// ------------------------------------------------------------------ missed answers

// Remembers the last answer that is done (time stamp "created" of the server), also across restarts.
static void mark_handled(const char *created)
{
    if (!created || !*created || strcmp(created, s_last) <= 0) return;
    strlcpy(s_last, created, sizeof(s_last));
    nvs_handle_t h;
    if (nvs_open("voice", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, nkey("last"), s_last);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void last_load(void)
{
    nvs_handle_t h;
    size_t len = sizeof(s_last);
    s_last[0] = 0;
    if (nvs_open("voice", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_str(h, nkey("last"), s_last, &len) != ESP_OK) s_last[0] = 0;
    nvs_close(h);
}

// "2026-12-18T16:26:03+00:00" (UTC) -> Unix time
static int64_t iso_to_epoch(const char *iso)
{
    int y, mo, d, h, mi, sec;
    if (!iso || sscanf(iso, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) != 6) return 0;
    y -= mo <= 2;
    int era = y / 400, yoe = y - era * 400;
    int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = (int64_t)era * 146097 + doe - 719468;
    return days * 86400 + h * 3600 + mi * 60 + sec;
}

static void reset_text(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.transcript[0] = 0;
    s_st.answer[0] = 0;
    s_st.error[0] = 0;
    s_st.paused = false;
    s_st.replay = s_st.again = false;
    s_st.mode = VE_ASK;
    xSemaphoreGive(s_lock);
}

// ------------------------------------------------------------------ queue (microSD)

static void late_save(void)
{
    nvs_handle_t h;
    if (nvs_open("voice", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, nkey("late2"), s_late, sizeof(s_late[0]) * (size_t)s_late_n);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void late_load(void)
{
    nvs_handle_t h;
    s_late_n = 0;
    s_foreign = false;
    if (nvs_open("voice", NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t foreign = 0;
    if (nvs_get_u8(h, nkey("foreign"), &foreign) == ESP_OK) s_foreign = foreign != 0;
    size_t len = sizeof(s_late);
    if (nvs_get_blob(h, nkey("late2"), s_late, &len) == ESP_OK) {
        s_late_n = (int)(len / sizeof(s_late[0]));
    } else {
        // Old format (only IDs): take it over, without time stamps
        static char old[10][40];
        len = sizeof(old);
        if (nvs_get_blob(h, nkey("late"), old, &len) == ESP_OK) {
            for (int i = 0; i < (int)(len / sizeof(old[0])); i++) {
                strlcpy(s_late[s_late_n].id, old[i], sizeof(s_late[0].id));
                s_late[s_late_n++].created[0] = 0;
            }
            nvs_erase_key(h, nkey("late"));
            nvs_commit(h);
        }
    }
    nvs_close(h);
    if (s_late_n) late_save();
}

static int late_find(const char *id)
{
    for (int i = 0; i < s_late_n; i++) {
        if (strcmp(s_late[i].id, id) == 0) return i;
    }
    return -1;
}

static void late_add(const char *id, const char *created)
{
    if (late_find(id) >= 0) return;
    if (s_late_n == LATE_MAX) {   // full: the oldest is then caught up normally
        memmove(&s_late[0], &s_late[1], sizeof(s_late[0]) * (LATE_MAX - 1));
        s_late_n--;
    }
    strlcpy(s_late[s_late_n].id, id, sizeof(s_late[0].id));
    strlcpy(s_late[s_late_n].created, created ? created : "", sizeof(s_late[0].created));
    s_late_n++;
    late_save();
}

static void late_remove(const char *id)
{
    pending_remove(id);   // done: the next question does not read it out again either
    int i = late_find(id);
    if (i < 0) return;
    memmove(&s_late[i], &s_late[i + 1], sizeof(s_late[0]) * (size_t)(s_late_n - i - 1));
    s_late_n--;
    late_save();
}

static void queued_update(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_st.queued != rq_count()) {
        s_st.queued = rq_count();
        s_st.seq++;
    }
    xSemaphoreGive(s_lock);
}

// Take answers of the gong list out of the waiting list again (the new question did not get out after all):
// otherwise check_missed shows them and the next question reads them out a second time
static void pending_drop_late(void)
{
    int w = 0;
    for (int i = 0; i < s_pending_n; i++) {
        if (late_find(s_pending[i].id) < 0) s_pending[w++] = s_pending[i];
    }
    s_pending_n = w;
}

// A stranger's voice has asked: take the owner's answers out of the waiting list and keep them in the gong list
// (NVS). The owner's next question gets them from there again.
static void pending_keep_private(const char *current)
{
    int w = 0;
    for (int i = 0; i < s_pending_n; i++) {
        if (s_pending[i].foreign || strcmp(s_pending[i].id, current) == 0) {   // the question just asked, always
            s_pending[w++] = s_pending[i];
        } else {
            late_add(s_pending[i].id, s_pending[i].created);
        }
    }
    s_pending_n = w;
}

// No network or server gone: the recording is on the card and gets out later
static void saved_offline(void)
{
    pending_drop_late();
    s_resend_live = true;
    if (xEventGroupGetBits(s_ev) & EV_START) {   // pressed again while sending: record right away, it gets out afterwards
        queued_update();
        ESP_LOGI(TAG, "sending interrupted by a new question, %d in the queue", rq_count());
        return;
    }
    audio_close();   // no sound of its own: start/stop sound are enough, the display says "saved"
    ps_idle();
    queued_update();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_st.error, tr("Saved. Will be sent when the Kiste is awake and connected"), sizeof(s_st.error));
    s_st.state = VE_SAVED;
    s_st.seq++;
    xSemaphoreGive(s_lock);
    ESP_LOGW(TAG, "recording %s saved, %d in the queue", s_rec_meta.id, rq_count());
}

static volatile bool s_queue_out;   // saved recordings are being sent: the log waits

// Send saved recordings (oldest first) as long as there is a network and nobody presses the key.
// The answers come later through check_missed: gong + display instead of reading out.
static void send_queue(void)
{
    s_queue_out = true;
    while (rq_count() > 0 && network_up() && !interrupted()) {
        rq_item_t it;
        if (!rq_open_oldest(&it)) break;
        rq_close();
        char job[40], created[40];
        wifi_ps(WIFI_PS_NONE);
        const sr_result_t sr = send_recording(job, created, &it, true);
        ps_idle();
        queued_update();
        if (sr == SR_REFUSED) {
            st_error(s_refused);   // instead of still "saved - will be sent ..."
            continue;
        }
        if (sr != SR_SENT) break;
        if (it.mode == VE_DICTATE) continue;   // it is in the list, there is no answer
        late_add(job, created);
        s_arrived++;
        ESP_LOGI(TAG, "saved recording sent now: job %s, %lu ms", job, (unsigned long)(it.samples / 16));
    }
    s_queue_out = false;
}

// Several recordings from the way have been sent. Until their answer is there it takes minutes, and nobody would know whether
// they have arrived: the server says so, and how long it will take. For that long the box stays awake to announce the answer.
// The sentence holds nothing private, so it is said without a tap.
static void tell_arrived(void)
{
    if (s_arrived < 2 || interrupted()) return;   // interrupted: next time, if they are still being worked on
    s_arrived = 0;
    static char buf[1024];
    char url[200], job[40] = "";
    snprintf(url, sizeof(url), "%s/api/box/arrived?device=%s", box_server_url(), box_device());
    wifi_ps(WIFI_PS_NONE);
    if (http_ask(HTTP_METHOD_POST, url, buf, sizeof(buf), 10000, 10000) == 200) {   // 404: an older server
        cJSON *j = cJSON_Parse(buf);
        const cJSON *secs = cJSON_GetObjectItem(j, "seconds");
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(j, "job"));
        if (cJSON_IsNumber(secs) && secs->valueint > 0) {
            const int64_t us = (secs->valueint * 3LL / 2 + 60) * 1000000;   // it is only an estimate
            s_hold_us = us < HOLD_AWAKE_US ? HOLD_AWAKE_US : us > HOLD_MOST_US ? HOLD_MOST_US : us;
            s_hold_since = esp_timer_get_time();
            ESP_LOGI(TAG, "all have arrived, the answer in about %d s", secs->valueint);
        }
        if (id) strlcpy(job, id, sizeof(job));
        cJSON_Delete(j);
    }
    // Do not cover an answer that nobody has read yet
    const bool reading = s_st.muted && s_st.state == VE_DONE && s_st.answer[0];
    if (!job[0] || s_st.late || reading || unnoticed() || interrupted()) {
        ps_idle();
        return;
    }
    reset_text();
    st_set(VE_THINKING);
    s_gong = box_power_screen() == BOX_SCREEN_OFF;
    if (s_gong) s_fg_pending = true;
    else if (s_fg_cb) s_fg_cb();
    bool srv_err, speaking;
    int heard;
    fetch_answer(job, 0, &srv_err, &heard, &speaking);   // interrupted or not: it is not repeated, and the model is not told
    s_gong = false;
    audio_close();
    ps_idle();
    st_set(VE_DONE);
}

static char s_job_question[512], s_job_answer[4096];   // of the job asked for last, only the engine task

// The answer is known and can be read out; the rest of a long one is still being voiced, faster than it is read. Before, the box
// waited for the last word of it, 70 s with 13 recordings. An older server only says when all is done.
static bool job_readable(const cJSON *job)
{
    return cJSON_IsTrue(cJSON_GetObjectItem(job, "done")) || cJSON_IsTrue(cJSON_GetObjectItem(job, "readable"));
}

// GET /api/jobs/<id>: is there an answer? Recognised text and answer for the display. FA_DONE = the server has said it,
// FA_BROKEN = it has an error with this one, FA_FAILED = not reachable
static fa_result_t fetch_job(const char *id, bool *done, char *transcript, size_t tlen, char *answer, size_t alen)
{
    char url[200];
    if (snprintf(url, sizeof(url), "%s/api/jobs/%s", box_server_url(), id) >= (int)sizeof(url)) return FA_BROKEN;
    const int cap = 64 * 1024;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    const int status = buf ? http_get(url, buf, cap, 10000, 10000) : 0;
    fa_result_t res = server_broken(status) ? FA_BROKEN : FA_FAILED;
    if (status == 200) {
        cJSON *j = cJSON_Parse(buf);
        if (j) {
            res = FA_DONE;
            *done = job_readable(j);
            const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(j, "transcript"));
            const char *a = cJSON_GetStringValue(cJSON_GetObjectItem(j, "answer"));
            text_copy(transcript, t ? t : "", tlen);
            text_copy(answer, a ? a : "", alen);
            cJSON_Delete(j);
        }
    } else if (status == 404) {
        res = FA_DONE;   // does not exist (any more): treat as done
        *done = true;
        transcript[0] = answer[0] = 0;
    }
    free(buf);
    return res;
}

// Answer to a recording that was sent late: show + gong, it is only read out when tapped.
typedef enum { LATE_OFFLINE, LATE_WAITS, LATE_SHOWN, LATE_NOTHING } late_result_t;   // NOTHING: gone, or answered together with another one
static late_result_t show_late(const char *id, const char *created)
{
    bool done = false;
    const fa_result_t r = fetch_job(id, &done, s_job_question, sizeof(s_job_question), s_job_answer, sizeof(s_job_answer));
    if (r == FA_FAILED) return LATE_OFFLINE;
    if (r != FA_DONE || !done) return LATE_WAITS;
    mark_handled(created);
    if (!s_job_answer[0]) {
        late_remove(id);
        return LATE_NOTHING;
    }
    // Stays in the gong list until it has been read out (or is read out with the next question): a
    // restart in between (update, deep sleep) would lose it otherwise
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_st.transcript, s_job_question, sizeof(s_st.transcript));
    strlcpy(s_st.answer, s_job_answer, sizeof(s_st.answer));
    s_st.error[0] = 0;
    s_st.replay = false;
    s_st.paused = false;
    s_st.late = true;
    s_st.hidden = unnoticed();   // the display is about to switch on by itself: whoever stands there should not read along
    const bool light = s_st.hidden;
    s_st.state = VE_DONE;
    s_st.seq++;
    xSemaphoreGive(s_lock);
    strlcpy(s_late_id, id, sizeof(s_late_id));
    ESP_LOGI(TAG, "answer to saved question %s shown", id);
    if (box_power_screen() == BOX_SCREEN_OFF && !light) {
        s_fg_pending = true;   // dark: only the gong, voice app to the front when somebody wakes the box
    } else if (s_fg_cb) {
        s_fg_cb();
    }
    if (!s_st.muted) {
        play_gong();
        audio_close();
    }
    return LATE_SHOWN;
}

// Tapped: read out the shown answer to a saved question
static void read_late(void)
{
    char id[40];
    strlcpy(id, s_late_id, sizeof(id));
    if (!id[0]) return;
    if (s_st.muted) {   // nothing to read out, the text is there already: works without network, too
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_st.late = s_st.hidden = false;
        xSemaphoreGive(s_lock);
        s_late_id[0] = 0;
        late_remove(id);
        st_set(VE_DONE);
        return;
    }
    reset_text();   // fetch_answer builds up the text again part by part
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.late = s_st.hidden = false;
    s_st.replay = true;
    xSemaphoreGive(s_lock);
    st_set(VE_THINKING);
    wifi_ps(WIFI_PS_NONE);
    bool srv_err, speaking;
    int heard;
    fa_result_t r = fetch_answer(id, 0, &srv_err, &heard, &speaking);
    audio_close();
    ps_idle();
    if (r == FA_FAILED) {
        st_error(tr("The answer cannot be loaded right now"));
        return;   // stays in the gong list: check_missed shows it again
    }
    s_late_id[0] = 0;
    if (r == FA_BROKEN) {   // its text was on the display. Announced again, it would fail again, every 15 s
        late_remove(id);
        st_error(tr("The answer cannot be loaded right now"));
        return;
    }
    if (r == FA_GONE) {
        late_remove(id);
        st_error(tr("The answer no longer exists"));
        return;
    }
    if (r == FA_INTERRUPTED && !speaking) return;   // pressed again before the first sound: stays in the list
    late_remove(id);   // read out, or stopped while reading out
    if (r == FA_DONE) {
        battery_tell();
        tell_finished();
        st_set(VE_DONE);
    }
}

static char s_again_id[40];   // under s_lock
static bool s_again_kids;

// An answer from an earlier conversation, as it was spoken then. It is not the answer to anything now: cut short, it is over, and
// the model does not hear of it.
static void read_again(void)
{
    char id[40];
    reset_text();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(id, s_again_id, sizeof(id));
    s_again_id[0] = 0;
    s_st.late = s_st.hidden = false;   // one that is shown comes back at the next look
    s_st.again = true;
    s_st.mode = s_again_kids ? VE_KIDS : VE_ASK;
    xSemaphoreGive(s_lock);
    s_late_id[0] = 0;
    if (!id[0]) return;
    st_set(VE_THINKING);
    wifi_ps(WIFI_PS_NONE);
    bool srv_err, speaking;
    int heard;
    s_again = true;
    const fa_result_t r = fetch_answer(id, 0, &srv_err, &heard, &speaking);
    s_again = false;
    audio_close();
    ps_idle();
    if (s_pending_n) xEventGroupSetBits(s_ev, EV_CHECK);   // one that was still awaited comes now
    if (r == FA_GONE) st_error(tr("The answer no longer exists"));
    else if (r == FA_FAILED || r == FA_BROKEN) st_error(tr("The answer cannot be loaded right now"));
    else if (r == FA_INTERRUPTED) st_set(VE_IDLE);
    else {
        tell_finished();
        st_set(VE_DONE);
    }
}

void ve_read_again(const char *id, bool kids)
{
    if (!s_ev || s_aside || ve_recording()) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_again_id, id, sizeof(s_again_id));
    s_again_kids = kids;
    // What is being read out ends, what is awaited comes afterwards. A recording on its way is not disturbed
    const bool now = s_st.state == VE_SPEAKING || (s_st.state == VE_THINKING && s_st.mode != VE_DICTATE);
    xSemaphoreGive(s_lock);
    xEventGroupSetBits(s_ev, now ? EV_AGAIN | EV_CANCEL : EV_AGAIN);
}

void ve_forget_shown(void)
{
    // Runs in the power task with the LVGL lock: do not wait long for the engine
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) != pdTRUE) return;
    forget_shown();
    xSemaphoreGive(s_lock);
}

void ve_read_late(void)
{
    if (s_st.late && s_late_id[0]) xEventGroupSetBits(s_ev, EV_READ);
}

static volatile bool s_keep_awake;
void ve_keep_awake(bool on) { s_keep_awake = on; }

bool ve_hold_awake(void)
{
    if (s_aside || s_keep_awake || (xEventGroupGetBits(s_ev) & EV_GONG)) return true;
    if (box_power_alone()) return false;   // what else is waiting has time until somebody is there
    if (s_st.paused && s_st.state == VE_SPEAKING && esp_timer_get_time() - s_paused_at < PAUSE_AWAKE_US) return true;
    if (s_st.state != VE_THINKING && rq_count() == 0 && (s_late_n == 0 || s_foreign)) {   // answers held back: waiting does not help
        s_hold_since = 0;
        s_hold_us = HOLD_AWAKE_US;
        return false;
    }
    if (s_st.state != VE_THINKING && !network_up()) return false;   // on the way: nothing can be sent or fetched, it waits on the card
    const int64_t now = esp_timer_get_time();
    if (!s_hold_since) s_hold_since = now;
    return now - s_hold_since < s_hold_us;
}

// How many finished answers are there for the owner? Only the number is shown, never the content.
// done: with an answer of its own
static void held_count(char (*ids)[40], const bool *foreign, const bool *done, int cnt)
{
    int n = 0;
    for (int k = 0; k < s_late_n && s_foreign; k++) {
        int i = 0;
        while (i < cnt && strcmp(ids[i], s_late[k].id) != 0) i++;
        if (i == cnt || (!foreign[i] && done[i])) n++;   // not in the list any more: older, so done long ago
    }
    held_set(n);
}

// Asks the server for answers of the box that were not read out yet, and reads them out in order.
static void check_missed(void)
{
    char url[200];
    snprintf(url, sizeof(url), "%s/api/jobs?limit=40&brief=1&device=%s", box_server_url(), box_device());
    const int cap = 96 * 1024;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!buf || http_get(url, buf, cap, 10000, 10000) != 200) {
        free(buf);
        return;
    }
    cJSON *arr = cJSON_Parse(buf);
    free(buf);
    if (!cJSON_IsArray(arr)) {
        cJSON_Delete(arr);
        return;
    }
    // Get ids + time stamps of the box jobs (the list is sorted by "created", oldest first)
    enum { MAXJ = 40 };
    static EXT_RAM_NOINIT_ATTR char ids[MAXJ][40], created[MAXJ][40];
    static bool foreign[MAXJ];   // kids mode or refused
    static bool done[MAXJ], open[MAXJ];
    int cnt = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        const char *src = cJSON_GetStringValue(cJSON_GetObjectItem(it, "source"));
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(it, "id"));
        const char *cr = cJSON_GetStringValue(cJSON_GetObjectItem(it, "created"));
        if (!src || strcmp(src, "box") != 0 || !id || !cr || cnt >= MAXJ) continue;
        strlcpy(ids[cnt], id, 40);
        strlcpy(created[cnt], cr, 40);
        const char *who = cJSON_GetStringValue(cJSON_GetObjectItem(it, "who"));
        foreign[cnt] = who && (strcmp(who, "kids") == 0 || strcmp(who, "reject") == 0 || strcmp(who, "unclear") == 0);
        open[cnt] = !job_readable(it);
        done[cnt] = !open[cnt] && !cJSON_GetObjectItem(it, "answered_in");
        cnt++;
    }
    cJSON_Delete(arr);
    if (!cnt) return;
    int64_t now = time(NULL);
    bool clock_ok = now > 1767225600;   // 2026: the clock is set by NTP
    if (!s_last[0]) {
        if (!clock_ok) return;   // clock not set yet: decide next time
        // First start with this function: only catch up the newest answer, if it is fresh (< 30 min)
        bool fresh = clock_ok && now - iso_to_epoch(created[cnt - 1]) < 30 * 60;
        mark_handled(fresh && cnt > 1 ? created[cnt - 2] : created[cnt - 1]);
        if (!fresh) return;
        if (cnt == 1) s_last[0] = 0;   // the only answer: read it out below anyway
    }
    // Answers to recordings sent late first, and independent of s_last: several of them arrive in the same
    // second (same "created"), the second would already count as done. One after the other:
    // the next one only when the shown one was read out or a new recording came.
    held_count(ids, foreign, done, cnt);
    if (s_late_n) {
        // In the order of sending (s_late), not of the server's list: within a second the order there is arbitrary
        for (int k = 0; k < s_late_n;) {
            char id[40];
            strlcpy(id, s_late[k].id, sizeof(id));
            int i = 0;
            while (i < cnt && strcmp(ids[i], id) != 0) i++;
            if (s_foreign && (i == cnt || !foreign[i])) {   // somebody else spoke last: the owner's answer waits
                k++;
                continue;
            }
            // Not listed any more: many have asked since. It is asked for by its ID all the same, the server says if it is gone
            const char *cr = i < cnt ? created[i] : s_late[k].created;
            if (clock_ok && *cr && now - iso_to_epoch(cr) > REPLAY_MAX_AGE_S) {
                late_remove(id);
                continue;
            }
            if (s_st.late || interrupted()) return;   // the shown one was not read out yet
            // Muted, it is read: only show the next one after the display was off
            if (s_st.muted && s_st.state == VE_DONE && s_st.answer[0] && box_power_screen() != BOX_SCREEN_OFF) return;
            char at[40];
            strlcpy(at, cr, sizeof(at));   // it points into the list, which gets shorter
            // One that is still being worked on, or that the server has an error with, does not hold up the others
            const late_result_t r = i < cnt && open[i] ? LATE_WAITS : show_late(id, at);
            if (r == LATE_SHOWN || r == LATE_OFFLINE) return;   // one per round
            if (r == LATE_WAITS) k++;
        }
    }
    bool told = false;
    for (int i = 0; i < cnt; i++) {
        if (s_last[0] && strcmp(created[i], s_last) <= 0) continue;
        if (late_find(ids[i]) >= 0) continue;   // handled above
        if (clock_ok && now - iso_to_epoch(created[i]) > REPLAY_MAX_AGE_S) {
            mark_handled(created[i]);   // too old, do not read out any more
            pending_remove(ids[i]);
            continue;
        }
        if (interrupted()) return;
        if (s_foreign && !foreign[i]) {   // somebody else spoke last: keep it for the owner's next question
            late_add(ids[i], created[i]);
            mark_handled(created[i]);
            held_count(ids, foreign, done, cnt);
            continue;
        }
        if (unnoticed()) {
            pending_remove(ids[i]);
            late_add(ids[i], created[i]);
            mark_handled(created[i]);
            xEventGroupSetBits(s_ev, EV_CHECK);
            continue;
        }
        ESP_LOGI(TAG, "getting missed answer %s (%s)", ids[i], created[i]);
        int from = 0;   // it was waiting already (interrupted while waiting): go on after what was heard
        for (int k = 0; k < s_pending_n; k++) {
            if (strcmp(s_pending[k].id, ids[i]) == 0) from = s_pending[k].after;
        }
        reset_text();
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_st.replay = true;
        xSemaphoreGive(s_lock);
        st_set(VE_THINKING);
        s_gong = box_power_screen() == BOX_SCREEN_OFF;
        if (s_gong) {
            s_fg_pending = true;   // dark: only gong + sound, voice app to the front when somebody wakes the box
        } else if (s_fg_cb) {
            s_fg_cb();   // voice app to the front
        }
        wifi_ps(WIFI_PS_NONE);
        bool srv_err, speaking;
        int heard;
        fa_result_t r = fetch_answer(ids[i], from, &srv_err, &heard, &speaking);
        audio_close();
        ps_idle();
        if (r == FA_FAILED) {
            keep_interrupted(ids[i], created[i], heard, false);   // next time go on after what was heard
            if (foreign[i]) pending_mark_foreign(ids[i]);
            st_error(tr(VE_ERR_LATER));
            return;
        }
        if (r == FA_INTERRUPTED) {   // pressed again: the recording comes first, the answer maybe afterwards
            if (!keep_interrupted(ids[i], created[i], heard, speaking)) {
                pending_remove(ids[i]);
            } else if (foreign[i]) {
                pending_mark_foreign(ids[i]);
            }
            mark_handled(created[i]);   // is in the waiting list now (or was heard)
            return;
        }
        pending_remove(ids[i]);   // otherwise the next question would read it out again
        mark_handled(created[i]);
        if (r == FA_BROKEN) {   // should the server get over it, it is announced
            late_add(ids[i], created[i]);
            st_error(tr("The answer cannot be loaded right now"));
            continue;
        }
        if (r == FA_DONE) {
            battery_tell();
            told = true;
        }
        st_set(r == FA_GONE ? VE_IDLE : VE_DONE);
    }
    if (told) tell_finished();   // only after the last one
}

// ------------------------------------------------------------------ battery notice

static const char *state_name(ve_state_t st)
{
    switch (st) {
    case VE_RECORDING: return "rec";
    case VE_SENDING: return "send";
    case VE_THINKING: return "wait";
    case VE_SPEAKING: return "speak";
    case VE_DONE: return "done";
    case VE_ERROR: return "error";
    case VE_SAVED: return "saved";
    default: return "idle";
    }
}

// true = the server answered with 200
static bool post_status_req(const cfg_server_t *s, const char *url, const char *body, size_t len)
{
    esp_http_client_config_t cfg = {.url = url, .method = HTTP_METHOD_POST, .timeout_ms = 5000};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    char auth[160];
    snprintf(auth, sizeof(auth), "Bearer %s", s->token);
    esp_http_client_set_header(c, "Authorization", auth);
    if (body) {
        esp_http_client_set_header(c, "Content-Type", "text/plain; charset=utf-8");
        esp_http_client_set_post_field(c, body, (int)len);
    }
    bool ok = esp_http_client_perform(c) == ESP_OK && esp_http_client_get_status_code(c) == 200;
    esp_http_client_cleanup(c);
    return ok;
}

// Upload the log: with microSD from there (also what is left of earlier starts, up to 128 KB a minute), otherwise
// from the ring buffer (at most 48 KB, all of it). boot = start counter, pos = byte in the log of this start.
// Not while somebody waits: it shares the Wi-Fi with the question and the answer. Nothing is lost, next minute again.
static void log_upload(const cfg_server_t *home, uint64_t *log_pos, char *buf, size_t chunk)
{
    char url[320];
    for (int i = 0; i < 16 && !ve_in_use() && !s_queue_out; i++) {
        uint32_t boot = box_boot_id();
        uint64_t from = *log_pos;
        uint32_t sd_pos = 0;
        size_t n;
        const bool sd = box_sdlog_active();
        if (sd) {
            n = box_sdlog_next(&boot, &sd_pos, buf, chunk);
            from = sd_pos;
        } else {
            if (i >= 6) break;
            n = box_log_read_since(log_pos, buf, chunk);
        }
        if (n == 0) break;
        snprintf(url, sizeof(url), "%s/api/box/log?device=%s&boot=%08lx&pos=%llu&uptime=%lld&version=%s", home->url,
                 box_device(), (unsigned long)boot, (unsigned long long)from, esp_timer_get_time() / 1000000, box_version());
        if (!post_status_req(home, url, buf, n)) {   // did not arrive: again next minute
            if (!sd) *log_pos = from;
            break;
        }
        if (sd) {
            box_sdlog_sent(boot, sd_pos + (uint32_t)n);
            if (boot == box_boot_id() && sd_pos + n > *log_pos) *log_pos = sd_pos + n;   // in case the card fails
        }
        if (n < chunk && (!sd || boot == box_boot_id())) break;
    }
}

// A box that soon falls asleep again reports more often, otherwise neither battery nor log would ever arrive
static int status_every_s(void)
{
    int dim, dark, sleep;
    cfg_screen_times(&dim, &dark, &sleep);
    return sleep / 2 < STATUS_EVERY_S ? sleep / 2 : STATUS_EVERY_S;
}

// Reports battery, state and access point every minute (server: data/box-battery.csv), also while the box
// waits, and uploads the new log lines (server: data/box-log/). So the log survives switching the box
// off and on; /lastlog only survives software restarts.
static void __attribute__((unused)) status_task(void *arg)
{
    static const char *screens[] = {"on", "dim", "off"};
    uint64_t log_pos = 0;   // upload from the ring buffer (without microSD)
    const size_t chunk = 8192;
    char *buf = heap_caps_malloc(chunk, MALLOC_CAP_SPIRAM);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000 * status_every_s()));
        int pct = -1, mv = 0;
        bool chg = false;
        const cfg_server_t *home = cfg_server_home();
        if (!box_home_path() || !online() || !box_battery_get(&pct, &mv, &chg)) continue;
        wifi_ap_record_t ap = {0};
        esp_wifi_sta_get_ap_info(&ap);
        box_screen_t sc = box_power_screen();
        char url[320];
        snprintf(url, sizeof(url), "%s/api/box/status?bat=%d&mv=%d&charging=%d&screen=%s&state=%s&rssi=%d&uptime=%lld&version=%s&icc=%d"
                 "&bssid=%02x%02x%02x%02x%02x%02x&ch=%d",
                 home->url, pct, mv, chg, sc <= BOX_SCREEN_OFF ? screens[sc] : "?", state_name(s_st.state),
                 ap.rssi, esp_timer_get_time() / 1000000, box_version(), box_power_charge_ma(),
                 ap.bssid[0], ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5], ap.primary);
        post_status_req(home, url, NULL, 0);
        if (!buf) continue;
        log_upload(home, &log_pos, buf, chunk);
    }
}

// ------------------------------------------------------------------ main loop

// As soon as the board manager is ready: read the queue on the card (once)
static void rq_ready_check(void)
{
    if (s_rq_ready || !s_board_ready) return;
    const int64_t t_init = esp_timer_get_time();
    rq_set_server(cfg_server_id());
    rq_init();   // microSD: read the queue, rescue a recording that was cut off
    s_rq_ready = true;
    ESP_LOGI(TAG, "queue ready after %d ms", (int)((esp_timer_get_time() - t_init) / 1000));
    queued_update();
}

// If the recording ran before the card was ready (woken by the talk key), it is only in RAM and lost when the upload
// fails. A short one can even be over before the card is there: so this is asked again on the way.
// Tried once per recording, a card on strike must not hold up everything. true = it is on the card.
static bool rec_to_card(void)
{
    rq_ready_check();
    if (s_rec_sd || s_card_tried || !s_rq_ready || !s_pcm_len) return s_rec_sd;
    s_card_tried = true;
    const int64_t t0 = esp_timer_get_time();
    s_rec_sd = rq_save(&s_rec_meta, s_pcm, s_pcm_len);
    ESP_LOGI(TAG, "recording saved to the microSD afterwards: %s (%d ms)", s_rec_sd ? "ok" : "failed",
             (int)((esp_timer_get_time() - t0) / 1000));
    return s_rec_sd;
}

// What was asked just now comes first, answers to recordings that were sent late after it
static void pending_late_last(void)
{
    static EXT_RAM_NOINIT_ATTR pending_t late[PENDING_MAX];
    int w = 0, n = 0;
    for (int i = 0; i < s_pending_n; i++) {
        if (late_find(s_pending[i].id) < 0) s_pending[w++] = s_pending[i];
        else late[n++] = s_pending[i];
    }
    memcpy(&s_pending[w], late, sizeof(pending_t) * (size_t)n);
}

// Is there something to read out for a recording that was sent late? If not yet, it stays in the gong list and is announced:
// waiting for it here takes minutes, and there may be a question in between.
static bool late_ready(const pending_t *p)
{
    bool done = false;
    const fa_result_t r = fetch_job(p->id, &done, s_job_question, sizeof(s_job_question), s_job_answer, sizeof(s_job_answer));
    if (r == FA_FAILED) pending_drop_late();   // no network: the others would not come either
    if (r != FA_DONE || !done) return false;
    if (!s_job_answer[0]) late_remove(p->id);   // answered together with another one
    return s_job_answer[0] != 0;
}

// Read out the waiting answers in their order. job: the new question among them, "" = none
static void answer_pending(const char *job)
{
    fa_result_t r = FA_DONE;
    bool srv_err = false, broken = false;
    while (s_pending_n) {
        pending_t cur = s_pending[0];
        bool is_new = strcmp(cur.id, job) == 0;
        // Too old as in check_missed; those kept (gong list) do not expire
        const int64_t t_now = time(NULL), t_cr = iso_to_epoch(cur.created);
        if (!is_new && late_find(cur.id) < 0 && t_now > 1767225600 && t_cr && t_now - t_cr > REPLAY_MAX_AGE_S) {
            pending_pop();
            continue;
        }
        if (!is_new && s_command[0] && command_wanted() && late_find(cur.id) >= 0) {
            pending_drop_late();   // "start a meeting": now, not after an old answer. That one is announced
            continue;
        }
        if (!is_new && late_find(cur.id) >= 0 && !late_ready(&cur)) {
            pending_remove(cur.id);
            continue;
        }
        if (interrupted()) {   // while asking for it
            r = FA_INTERRUPTED;
            break;
        }
        if (!is_new) reset_text();   // older answer: its own text on the display
        st_set(VE_THINKING);
        bool speaking;
        int heard;
        wifi_ps(WIFI_PS_NONE);
        r = fetch_answer(cur.id, cur.after, &srv_err, &heard, &speaking);
        audio_close();
        if (r == FA_INTERRUPTED) {
            if (!keep_interrupted(cur.id, cur.created, heard, speaking)) {
                pending_pop();
                late_remove(cur.id);   // stopped while reading out: counts as heard
            }
            break;
        }
        if (r == FA_FAILED) {   // check_missed (or the next question) catches up after what was heard
            s_pending[0].after = heard;
            break;
        }
        pending_pop();
        if (r == FA_GONE) {
            r = FA_DONE;
            srv_err = is_new;
        }
        if (r == FA_BROKEN || (r == FA_DONE && unnoticed())) {   // broken: announced, should the server get over it
            late_add(cur.id, cur.created);
            xEventGroupSetBits(s_ev, EV_CHECK);   // announce soon
        } else {
            late_remove(cur.id);   // if it was one sent late: done
        }
        mark_handled(cur.created);
        if (r == FA_BROKEN) {
            broken = broken || is_new;
            r = FA_DONE;
        }
        if (r == FA_DONE && s_back.id[0] && strcmp(cur.id, s_back_by) == 0) {
            if (!s_nothing_said || !resume_cut()) s_back.id[0] = 0;
        }
        if (!is_new && s_pending_n && strcmp(s_pending[0].id, job) == 0) reset_text();
    }
    ps_idle();
    if (r == FA_DONE) {
        battery_tell();
        tell_finished();
    }
    if (s_foreign && s_late_n) xEventGroupSetBits(s_ev, EV_CHECK);   // show soon that something is waiting for the owner
    if (xEventGroupGetBits(s_ev) & (EV_START | EV_AGAIN)) return;   // pressed again: record again at once
    xEventGroupClearBits(s_ev, EV_CANCEL);
    if (r == FA_DONE && broken) {
        st_error(tr("The answer cannot be loaded right now"));
    } else if (r == FA_DONE && !srv_err) {
        st_set(VE_DONE);
    } else if (r == FA_DONE) {
        st_error(tr("That did not work"));
    } else if (s_st.state != VE_ERROR) {
        st_error(tr(VE_ERR_LATER));
    }
}

// The text of a dictation is there: show it. Nothing is read out, but an answer that was still to come goes on.
static void dictated(void)
{
    ps_idle();
    s_back.id[0] = 0;
    if (xEventGroupGetBits(s_ev) & EV_START) return;   // pressed again: record again at once
    if (xEventGroupClearBits(s_ev, EV_CANCEL) & EV_CANCEL) {
        st_set(VE_IDLE);
        return;
    }
    if (!s_text[0]) {
        st_error(tr("I did not understand anything"));
        return;
    }
    if (s_pending_n) {
        answer_pending("");
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_st.answer, s_text, sizeof(s_st.answer));
    s_st.inserted = s_inserted;
    s_st.changed = s_changed;
    xSemaphoreGive(s_lock);
    if (box_power_screen() == BOX_SCREEN_OFF) tell_finished();   // otherwise nothing was read out that could be over
    st_set(VE_DONE);
}

// Sends the last recording (s_rec_meta), older waiting ones before, and reads out the answers: first the one to this question,
// then those to what was sent late, as far as they are there. queued: it is on the microSD and stays there if the server cannot be reached.
static void send_and_answer(bool queued)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.mode = (ve_mode_t)s_rec_meta.mode;
    xSemaphoreGive(s_lock);
    s_text[0] = 0;
    s_inserted = s_changed = false;
    audio_close();   // no I2S during upload/waiting, the answer opens it again
    // Older saved recordings first, in their order: otherwise the model gets the new question before
    // the old ones. If it is the same conversation, their answers are read out before (waiting list).
    bool older_ok = true;
    while (queued && s_pending_n < PENDING_MAX - 1 && rq_count() > 1 && !interrupted()) {
        rq_item_t it;
        if (!rq_open_oldest(&it)) break;
        rq_close();
        if (strcmp(it.id, s_rec_meta.id) == 0) break;   // the new one is the oldest left: done
        char oj[40], oc[40];
        const sr_result_t sr = send_recording(oj, oc, &it, true);
        if (sr == SR_REFUSED) {
            play_tone(TONE_TOCK);   // an older recording was dropped; the new one gets out right afterwards
            audio_close();
            continue;
        }
        if (sr != SR_SENT) {
            older_ok = false;
            break;
        }
        if (it.mode == VE_DICTATE) {
            queued_update();
            continue;
        }
        if (is_old(&it)) {   // the server answers them together, that takes minutes
            s_arrived++;
            late_add(oj, oc);
        } else {
            pending_add(oj, oc);   // to the end of the waiting list, is read out in order
            if (s_up_foreign) pending_mark_foreign(oj);
        }
        queued_update();
        ESP_LOGI(TAG, "older saved recording sent first: job %s", oj);
    }
    if (!older_ok) {   // an older one does not get out: the new one must not overtake it, both stay saved
        saved_offline();
        return;
    }
    char job[40], created[40];
    const sr_result_t sr = send_recording(job, created, &s_rec_meta, queued);
    if (sr != SR_SENT) {
        if (sr != SR_REFUSED && (queued || rec_to_card())) {
            saved_offline();
            return;
        }
        pending_drop_late();
        play_tone(TONE_TOCK);
        audio_close();
        ps_idle();
        queued_update();
        st_error(sr == SR_REFUSED ? s_refused : tr("Server not reachable"));
        return;
    }
    if (s_rec_meta.mode == VE_DICTATE) {
        queued_update();
        dictated();
        return;
    }
    if (!queued) s_cut[0] = 0;   // the note has reached the server
    queued_update();
    ESP_LOGI(TAG, "job %s, recording of %u ms, at the server %d ms after the release", job, (unsigned)s_st.rec_ms,
             (int)((esp_timer_get_time() - s_rec_end) / 1000));
    if (s_back.id[0] && !s_back_by[0]) strlcpy(s_back_by, job, sizeof(s_back_by));
    // New question to the end of the waiting list: first interrupted older answers, then this one
    pending_add(job, created);
    if (s_up_foreign) pending_mark_foreign(job);
    if (s_foreign) {   // kids mode: only read out the answers to them, the owner's wait
        ESP_LOGI(TAG, "other voice: the waiting answers of the owner stay where they are");
        pending_keep_private(job);
    } else {
        // Somebody is there, so what was sent late is read out as well, once this one is answered. All of it stays in the gong
        // list until then.
        for (int k = 0; k < s_late_n && s_pending_n < PENDING_MAX; k++) pending_add(s_late[k].id, s_late[k].created);
        pending_late_last();
    }
    answer_pending(job);
    if (s_arrived > 1 && !s_foreign) xEventGroupSetBits(s_ev, EV_CHECK);   // say soon that the others have arrived
}

// Between two conversations: change to the server s_want. What is open with the old one stays with it (answers in
// NVS, recordings on the card) and goes on as soon as it is chosen again.
static void leave_server(void)
{
    for (int i = 0; i < s_pending_n; i++) late_add(s_pending[i].id, s_pending[i].created);
}

static void enter_server(int from)
{
    const int to = cfg_server_id();
    ESP_LOGI(TAG, "server %d instead of %d: %s", to, from, cfg_server()->name);
    s_pending_n = 0;
    s_cut[0] = s_late_id[0] = s_back.id[0] = 0;
    xEventGroupClearBits(s_ev, EV_AGAIN);   // it does not know that answer
    s_resend_live = s_fg_pending = false;
    last_load();
    late_load();
    rq_set_server(to);
    held_set(0);
    reset_text();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st.late = s_st.hidden = false;
    xSemaphoreGive(s_lock);
    queued_update();
    st_set(VE_IDLE);
    box_wg_notify();   // the new one may not need the tunnel, or need it now
}

// Does another server answer? Without the token. One behind the tunnel cannot be asked before it is in use.
static bool answers(int wanted)
{
    int id = 0;
    const cfg_server_t *s;
    for (int i = 0; (s = cfg_server_at(i, &id)) && id != wanted; i++) {}
    if (!s) return false;
    if (box_wg_enabled() && cfg_behind_tunnel(s->url) && !box_wg_connected()) return true;
    char url[160], buf[512];
    snprintf(url, sizeof(url), "%s/health", s->url);
    return http_get(url, buf, sizeof(buf), 3000, 3000) == 200;
}

static void switch_server(void)
{
    if (s_new_servers) {   // setup: new addresses count from now on, even the server in use may be gone
        s_new_servers = false;
        const int from = cfg_server_id(), to = cfg_servers_next_id();
        if (to && to != from) leave_server();
        if (cfg_servers_apply()) ESP_LOGI(TAG, "list of servers taken over");
        if (cfg_server_id() != from) enter_server(from);
        else box_wg_notify();
    }
    const int from = cfg_server_id(), asked = __atomic_exchange_n(&s_try, 0, __ATOMIC_SEQ_CST);
    int to = __atomic_exchange_n(&s_want, 0, __ATOMIC_SEQ_CST);   // set by the screen
    if (!to && asked && asked != from) {
        if (answers(asked)) {
            to = asked;
        } else if (!interrupted()) {   // stay: with a server that is switched off nobody could be asked to change back
            ESP_LOGW(TAG, "server %d does not answer, staying with %d", asked, from);
            s_silent_at = esp_timer_get_time();
            play_tone(TONE_TOCK);
            audio_close();
        }
    }
    if (!to || to == from) return;
    leave_server();
    if (cfg_server_use(to)) enter_server(from);
}

// Also in the middle of a conversation: that one ends with the old addresses
static void setup_closed(void)
{
    if (!cfg_servers_next_id()) return;
    s_new_servers = true;
    xEventGroupSetBits(s_ev, EV_SWITCH);
}

bool ve_use_server(int id)
{
    // A recording belongs to the server it was spoken for. On the card it waits there for that server.
    if (!s_ev || s_aside || ve_recording() || (s_st.state == VE_SENDING && !s_rec_sd)) return false;
    s_silent_at = 0;
    s_want = id;
    xEventGroupSetBits(s_ev, EV_SWITCH | EV_CANCEL);
    return true;
}

void ve_try_server(int id)
{
    if (!s_ev) return;
    s_silent_at = 0;
    s_try = id;
    xEventGroupSetBits(s_ev, EV_SWITCH);
}

bool ve_server_silent(void) { return s_silent_at && esp_timer_get_time() - s_silent_at < 20 * 1000000LL; }

static void engine_task(void *arg)
{
    TickType_t wait = pdMS_TO_TICKS(8000);   // look for the first time shortly after the start
    late_load();
    TickType_t next_check = xTaskGetTickCount() + wait;
    for (;;) {
        rq_ready_check();
        if (s_resend_live && (int32_t)(next_check - xTaskGetTickCount()) > (int32_t)pdMS_TO_TICKS(RESEND_CHECK_MS)) {
            next_check = xTaskGetTickCount() + pdMS_TO_TICKS(RESEND_CHECK_MS);
        }
        // Answer shown in the dark: voice app to the front as soon as somebody wakes the display (look often)
        const int32_t left = (int32_t)(next_check - xTaskGetTickCount());   // safe against overflow
        TickType_t until = left > 0 ? (TickType_t)left : 0;
        if (s_fg_pending && until > pdMS_TO_TICKS(500)) until = pdMS_TO_TICKS(500);
        EventBits_t got = xEventGroupWaitBits(s_ev, EV_START | EV_CHECK | EV_JINGLE | EV_GONG | EV_READ | EV_AGAIN | EV_SWITCH, pdFALSE, pdFALSE,
                                              until);
        // Cancel without a recording: do not leave it set, otherwise everything counts as interrupted when idle
        // and missed answers never come
        if (!(got & EV_START)) xEventGroupClearBits(s_ev, EV_CANCEL);
        if (got & EV_SWITCH) {   // before anything else: a key pressed just now already means the new server
            xEventGroupClearBits(s_ev, EV_SWITCH);
            switch_server();
            next_check = xTaskGetTickCount() + pdMS_TO_TICKS(1000);
            continue;
        }
        if (s_aside) {
            xEventGroupClearBits(s_ev, EV_START | EV_STOP | EV_CHECK | EV_JINGLE | EV_GONG | EV_READ | EV_AGAIN);
            battery_check();
            next_check = xTaskGetTickCount() + pdMS_TO_TICKS(2000);
            continue;
        }
        if (s_fg_pending && box_power_screen() != BOX_SCREEN_OFF && s_fg_cb) {
            s_fg_pending = false;
            s_fg_cb();
        }
        // Read out in the dark: forget the text after a minute, otherwise whoever wakes the box later reads it
        if (box_power_screen() == BOX_SCREEN_OFF && s_st.state == VE_DONE && !s_st.late &&
            esp_timer_get_time() - s_done_at > 60 * 1000000LL) {
            ve_forget_shown();
            s_fg_pending = false;
        }
        const bool due = (int32_t)(xTaskGetTickCount() - next_check) >= 0;
        if (!got && !due) continue;   // only looking at the display
        if (due || (got & EV_CHECK)) {
            battery_check();
            // While recordings or their answers are open, look more often
            next_check = xTaskGetTickCount() +
                         pdMS_TO_TICKS(rq_count() > 0 || (s_late_n > 0 && !s_foreign) ? QUEUE_CHECK_MS : CHECK_EVERY_MS);
        }
        if ((got & EV_JINGLE) && !(got & EV_START)) {
            xEventGroupClearBits(s_ev, EV_JINGLE);
            int kind = s_jingle;
            // At the start the audio chips may not be ready yet: try a few times
            for (int i = 0; i < 10 && !interrupted() && !play_jingle(kind); i++) pause_ms(500);
            audio_close();
            if (s_jingle_done) xSemaphoreGive(s_jingle_done);
            continue;
        }
        if ((got & EV_GONG) && !(got & EV_START)) {
            play_gong();
            audio_close();
            xEventGroupClearBits(s_ev, EV_GONG);   // only now: until then the box stays awake
            continue;
        }
        if ((got & EV_READ) && !(got & EV_START)) {
            xEventGroupClearBits(s_ev, EV_READ);
            read_late();
            continue;
        }
        if ((got & EV_AGAIN) && !(got & EV_START)) {
            xEventGroupClearBits(s_ev, EV_AGAIN);
            read_again();
            continue;
        }
        if (!(got & EV_START)) {
            xEventGroupClearBits(s_ev, EV_CHECK);
            // If the last recording only just did not get out (change of Wi-Fi), the person is still there: send it
            // and read out the answer as usual. Later there is only gong + display (send_queue, check_missed).
            if (s_resend_live && (rq_count() == 0 || esp_timer_get_time() - s_rec_end > RESEND_LIVE_US)) {
                s_resend_live = false;
            }
            if (box_power_alone()) {   // nobody is there: an answer would be read out to an empty room
                next_check = xTaskGetTickCount() + pdMS_TO_TICKS(2000);
                continue;
            }
            // Muted and dark there would be neither sound nor gong: then rather show it later
            const bool unheard = s_st.muted && box_power_screen() == BOX_SCREEN_OFF;
            if (network_up() && s_resend_live && !unheard && !interrupted()) {
                wifi_ps(WIFI_PS_NONE);   // for the probe as well
                if (!server_reachable()) {
                    ps_idle();
                    continue;   // leave "saved" on the display, once more soon
                }
                ESP_LOGI(TAG, "recording %s is sent like a normal question", s_rec_meta.id);
                s_resend_live = false;   // if it fails again, saved_offline() sets it anew
                reset_text();
                if (box_power_screen() == BOX_SCREEN_OFF) {
                    box_power_keep_dark();   // dark by now: leave it, gong + sound are enough
                    s_fg_pending = true;
                } else if (s_fg_cb) {
                    s_fg_cb();   // voice app to the front: text and pause key
                }
                xSemaphoreTake(s_lock, portMAX_DELAY);
                s_st.late = s_st.hidden = false;
                s_st.state = VE_SENDING;
                s_st.seq++;
                xSemaphoreGive(s_lock);
                s_late_id[0] = 0;   // older answer on the display: is read out before (as with a new question)
                send_and_answer(true);
                continue;
            }
            if (network_up()) {
                send_queue();
                if (!rq_count()) tell_arrived();
                check_missed();
            }
            if (!(xEventGroupGetBits(s_ev) & EV_START)) continue;
        }
        const bool released = xEventGroupClearBits(s_ev, EV_START | EV_STOP | EV_CANCEL | EV_CHECK | EV_AGAIN) & EV_STOP;
        if (released) {   // released before the microphone was running: otherwise the recording would never end
            play_tone(TONE_TOCK);
            audio_close();
            // As with every new recording: a late answer on the display comes back at the next look
            reset_text();
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_st.late = s_st.hidden = false;
            xSemaphoreGive(s_lock);
            s_late_id[0] = 0;
            if (!s_back_by[0] && resume_cut()) answer_pending("");
            else st_error(tr("Wait for the sound, then talk"));
            continue;
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_st.paused = false;
        s_st.replay = false;
        xSemaphoreGive(s_lock);
        wifi_ps(WIFI_PS_NONE);   // Power saving costs a lot of throughput and latency: off while working
        if (!record()) {
            xEventGroupClearBits(s_ev, EV_CANCEL);
            audio_close();
            if (s_too_short && !s_back_by[0] && resume_cut()) {
                reset_text();
                answer_pending("");
                continue;
            }
            ps_idle();
            if (s_st.state != VE_ERROR) st_set(VE_IDLE);
            continue;
        }
        rec_to_card();
        // Leave the recording state at once; without Wi-Fi (e.g. just after waking up) "waiting for Wi-Fi"
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_st.wait_net = !network_up();
        s_st.state = VE_SENDING;
        s_st.seq++;
        xSemaphoreGive(s_lock);
        const bool net = wait_network();
        const bool queued = rec_to_card();   // is on the microSD: does not get lost without a network
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_st.wait_net = false;
        s_st.seq++;
        xSemaphoreGive(s_lock);
        if (!net) {
            if (queued) {
                saved_offline();
                continue;
            }
            play_tone(TONE_TOCK);
            audio_close();
            ps_idle();
            st_error(tr("No Wi-Fi, recording dropped"));
            continue;
        }
        send_and_answer(queued);
    }
}

void ve_board_ready(void)
{
    s_board_ready = true;
    if (s_ev) xEventGroupSetBits(s_ev, EV_CHECK);   // wake the engine: read the queue
}

// Not in the middle of a conversation, and not when the box only woke up for a moment by itself
static bool no_update(void) { return ve_in_use() || box_power_alone(); }

void ve_init(void)
{
    if (s_ev) return;
    s_ev = xEventGroupCreate();
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_ERROR);   // otherwise reports every short wait as "timed out"
    s_lock = xSemaphoreCreateMutex();
    go_on_after_sleep();
    s_pcm = heap_caps_malloc((size_t)RQ_RATE * MAX_REC_S * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    s_text = heap_caps_calloc(1, sizeof(s_st.answer), MALLOC_CAP_SPIRAM);
    nvs_handle_t h;
    uint8_t mute = 0, told = 0;
    if (nvs_open("voice", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "mute", &mute);
        nvs_get_u8(h, "battold", &told);
        nvs_close(h);
    }
    s_st.muted = mute;
    s_bat_told = told != 0;
    last_load();
    if (esp_audio_dec_check_audio_type(ESP_AUDIO_TYPE_MP3) != ESP_AUDIO_ERR_OK) esp_mp3_dec_register();
    box_setup_set_closed_cb(setup_closed);
    box_service_set_busy_cb(no_update);
    // Only HTTP, so its stack is in PSRAM. Below the engine, which must not run out of sound.
    if (xTaskCreatePinnedToCoreWithCaps(ahead_task, "voice_ahead", 8192, NULL, 4, &s_ahead_task, 1, MALLOC_CAP_SPIRAM) != pdPASS)
        s_ahead_task = NULL;
    // internal stack: I2S/codec, HTTP and MP3 decoder
    if (xTaskCreatePinnedToCore(engine_task, "voice", 16384, NULL, 5, NULL, 1) != pdPASS)
        ESP_LOGE(TAG, "no memory for recording and reading out");
#if CONFIG_BOX_SYSTEM_SOUNDS
    s_jingle_done = xSemaphoreCreateBinary();
    box_service_set_ota_start_cb(ota_started);
    // Start sound only on a real start; after an update (other version than at the last start) the update sound
    if (esp_reset_reason() != ESP_RST_DEEPSLEEP) {
        char prev[40] = "";
        size_t plen = sizeof(prev);
        if (nvs_open("voice", NVS_READWRITE, &h) == ESP_OK) {
            nvs_get_str(h, "bootver", prev, &plen);
            if (strcmp(prev, box_version()) != 0) {
                nvs_set_str(h, "bootver", box_version());
                nvs_commit(h);
            }
            nvs_close(h);
        }
        ve_play_jingle(prev[0] && strcmp(prev, box_version()) != 0 ? VE_JINGLE_UPDATED : VE_JINGLE_START);
    }
#endif
#if BOX_STATUS_REPORT
    // only HTTP, so its stack is in PSRAM (internal RAM is scarce)
    if (xTaskCreatePinnedToCoreWithCaps(status_task, "box_status", 6656, NULL, 2, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS)
        ESP_LOGE(TAG, "no memory to report to the server");
#endif
}
