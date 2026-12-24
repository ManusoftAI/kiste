// Two tasks: the encoder reads the microphones and must never wait, the other one writes to the card, which sometimes
// hangs for a moment. Between them a buffer for about 25 s.
#include "meeting.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "box_battery.h"
#include "box_config.h"
#include "box_power.h"
#include "box_service.h"
#include "box_setup.h"
#include "bsp_board_extra.h"
#include "encoder/esp_audio_enc.h"
#include "encoder/impl/esp_opus_enc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/message_buffer.h"
#include "freertos/task.h"
#include "meeting_file.h"
#include "meeting_upload.h"
#include "storage_service.h"
#include "voice_engine.h"

static const char *TAG = "meeting";

#define SLOTS 4                              // ES7210 TDM: mic1, echo reference, mic2, empty
#define FRAME (MF_RATE / 1000 * MF_PACKET_MS)
#define BITRATE 40000                        // the least the encoder takes at 24 kHz: 18 MB an hour
#define BUFFER_BYTES (128 * 1024)
#define MIC_GAIN 30.0f                       // people sit further away than when talking to the box (24 dB)
#define BAT_STOP_PCT 5                       // below, the box may go off at any moment
#define BAT_START_PCT 10
#define ROOM_BYTES (20 * 1000 * 1000)        // about an hour
#define DROP_FRAMES 15                       // settling of the converters, 300 ms

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile meet_state_t s_state;
static volatile meet_note_t s_note;
static volatile uint32_t s_seconds;
static volatile int s_level;
static volatile bool s_stop, s_enc_done;
static volatile meet_note_t s_enc_note;
static MessageBufferHandle_t s_packets;

// What the encoder saw since the last report, for the log
static volatile uint32_t s_busy_us, s_worst_us, s_clipped;
static volatile int s_peak;

static bool audio_open(void)
{
    // The voice engine may need a moment to finish what it is doing
    for (int i = 0; bsp_extra_audio_session_acquire(BSP_EXTRA_AUDIO_OWNER_MEETING) != ESP_OK; i++) {
        if (i == 10 || s_stop) return false;
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (bsp_extra_codec_init() == ESP_OK &&
        bsp_extra_codec_set_voice_fs(MF_RATE, CODEC_DEFAULT_BIT_WIDTH, SLOTS, BSP_EXTRA_ES7210_TDM_ALL_SLOTS_MASK,
                                     BSP_EXTRA_ES7210_PHYSICAL_FRONT_MIC_MASK) == ESP_OK &&
        bsp_extra_codec_set_mic_gain(BSP_EXTRA_ES7210_PHYSICAL_FRONT_MIC_MASK, MIC_GAIN) == ESP_OK) return true;
    bsp_extra_audio_session_release(BSP_EXTRA_AUDIO_OWNER_MEETING);
    return false;
}

static meet_note_t encode(void)
{
    esp_opus_enc_config_t cfg = {
        .sample_rate = MF_RATE, .channel = 1, .bits_per_sample = 16, .bitrate = BITRATE,
        .frame_duration = ESP_OPUS_ENC_FRAME_DURATION_20_MS, .application_mode = ESP_OPUS_ENC_APPLICATION_VOIP,
        .complexity = 0, .enable_vbr = true,
    };
    void *enc = NULL;
    int in_size = 0, out_size = 0;
    int16_t *raw = heap_caps_malloc(FRAME * SLOTS * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    int16_t *pcm = heap_caps_aligned_alloc(16, FRAME * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    uint8_t *out = NULL;
    meet_note_t note = MEET_AUDIO;
    if (!raw || !pcm || esp_opus_enc_open(&cfg, sizeof(cfg), &enc) != ESP_AUDIO_ERR_OK ||
        esp_opus_enc_get_frame_size(enc, &in_size, &out_size) != ESP_AUDIO_ERR_OK || in_size != FRAME * 2) {
        ESP_LOGE(TAG, "no encoder (frame %d bytes)", in_size);
        goto end;
    }
    if (out_size < MF_MAX_PACKET) out_size = MF_MAX_PACKET;
    out = heap_caps_aligned_alloc(16, (size_t)out_size, MALLOC_CAP_SPIRAM);
    if (!out || !audio_open()) goto end;
    int errors = 0, drop = DROP_FRAMES;
    uint32_t n = 0;
    while (!s_stop) {
        size_t got = 0;
        if (bsp_extra_i2s_read(raw, FRAME * SLOTS * sizeof(int16_t), &got, 1000) != ESP_OK) {
            if (++errors > 100) break;
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        errors = 0;
        if (drop && drop--) continue;
        const int64_t t0 = esp_timer_get_time();
        int peak = 0;
        uint32_t clipped = 0;
        for (int f = 0; f < FRAME; f++) {
            const int a = raw[f * SLOTS], b = raw[f * SLOTS + 2], v = (a + b) / 2;
            pcm[f] = (int16_t)v;
            if (abs(v) > peak) peak = abs(v);
            if (abs(a) > 32700 || abs(b) > 32700) clipped++;
        }
        if (n && n % MF_PIECE_PACKETS == 0) esp_opus_enc_reset(enc);   // every piece can be decoded by itself
        esp_audio_enc_in_frame_t in = {.buffer = (uint8_t *)pcm, .len = (uint32_t)in_size};
        esp_audio_enc_out_frame_t o = {.buffer = out, .len = (uint32_t)out_size};
        if (esp_opus_enc_process(enc, &in, &o) != ESP_AUDIO_ERR_OK) {
            ESP_LOGE(TAG, "the encoder failed");
            goto close;
        }
        const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
        s_busy_us += us;
        if (us > s_worst_us) s_worst_us = us;
        if (peak > s_peak) s_peak = peak;
        s_clipped += clipped;
        s_level = peak * 100 / 12000 > 100 ? 100 : peak * 100 / 12000;
        if (xMessageBufferSend(s_packets, out, o.encoded_bytes, 0) != o.encoded_bytes) {
            ESP_LOGE(TAG, "the card cannot keep up");
            note = MEET_CARD;
            goto close;
        }
        s_seconds = ++n / (1000 / MF_PACKET_MS);
        s_state = MEET_RECORDING;
    }
    if (s_stop) note = MEET_OK;
close:
    bsp_extra_codec_dev_stop();
    bsp_extra_audio_session_release(BSP_EXTRA_AUDIO_OWNER_MEETING);
end:
    if (enc) esp_opus_enc_close(enc);
    free(raw);
    free(pcm);
    free(out);
    return note;
}

static void encoder_task(void *arg)
{
    s_enc_note = encode();
    s_enc_done = true;
    vTaskSuspend(NULL);   // the other task deletes it: its stack is in the PSRAM
}

static bool battery(int *pct, int *mv)   // false = almost empty
{
    bool charging = false;
    *pct = -1;
    *mv = 0;
    return !box_battery_get(pct, mv, &charging) || *pct < 0 || charging || *pct > BAT_STOP_PCT;
}

static void report(int minute)
{
    int pct, mv;
    battery(&pct, &mv);
    ESP_LOGI(TAG, "minute %d: battery %d %%, %d mV, encoder %lu %% (worst %lu ms), peak %d, clipped %lu, internal %u",
             minute, pct, mv, (unsigned long)(s_busy_us / 600000), (unsigned long)(s_worst_us / 1000), s_peak,
             (unsigned long)s_clipped, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    s_busy_us = s_worst_us = s_clipped = 0;
    s_peak = 0;
}

static meet_note_t record(void)
{
    static EXT_RAM_NOINIT_ATTR uint8_t packet[MF_MAX_PACKET];
    meet_note_t note = MEET_OK;
    TaskHandle_t enc = NULL;
    const time_t now = time(NULL);
    const bool clock_ok = now > 1767225600;
    char id[40];
    struct tm tm;
    localtime_r(&now, &tm);
    const size_t n = clock_ok ? strftime(id, sizeof(id), "%Y%m%d-%H%M%S-", &tm) : (size_t)sprintf(id, "undated-");
    snprintf(id + n, sizeof(id) - n, "%04x", (unsigned)(esp_random() & 0xffff));
    if (!mf_begin(id, clock_ok ? (int64_t)now : 0, cfg_server_id())) {
        ESP_LOGE(TAG, "cannot create the recording");
        return MEET_CARD;
    }
    ESP_LOGI(TAG, "recording %s", id);
    // Stack as the maker of the encoder says; not in the internal RAM, there is not that much left
    if (xTaskCreatePinnedToCoreWithCaps(encoder_task, "meet_enc", 40 * 1024, NULL, 6, &enc, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        mf_end("audio");
        return MEET_AUDIO;
    }
    int minute = 0;
    report(minute);
    for (;;) {
        const bool last = s_enc_done;   // before looking: what came until then is in the buffer
        const size_t len = xMessageBufferReceive(s_packets, packet, sizeof(packet), last ? 0 : pdMS_TO_TICKS(200));
        if (len && note != MEET_CARD && !mf_packet(packet, len)) {
            ESP_LOGE(TAG, "writing to the card failed");
            note = MEET_CARD;
            s_stop = true;
        }
        if (!len && last) break;
        if (s_stop && s_state == MEET_RECORDING) s_state = MEET_SAVING;
        const uint32_t p = mf_packets();
        if (len && p % (60 * 1000 / MF_PACKET_MS) == 0) report(++minute);
        int pct, mv;
        if (len && p % (10 * 1000 / MF_PACKET_MS) == 0 && !battery(&pct, &mv) && !s_stop) {
            ESP_LOGW(TAG, "battery almost empty (%d %%), ending the recording", pct);
            note = MEET_BATTERY;
            s_stop = true;
        }
    }
    if (note == MEET_OK) note = s_enc_note;
    ESP_LOGI(TAG, "stack never used: encoder %u, writer %u bytes", (unsigned)uxTaskGetStackHighWaterMark(enc),
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    vTaskDeleteWithCaps(enc);
    static const char *const why[] = {[MEET_OK] = "stopped", [MEET_BATTERY] = "battery", [MEET_CARD] = "card",
                                      [MEET_AUDIO] = "audio"};
    if (!mf_end(why[note])) note = MEET_CARD;
    ESP_LOGI(TAG, "%s ended after %lu s: %s", id, (unsigned long)s_seconds, why[note]);
    return note;
}

static void meeting_task(void *arg)
{
    storage_service_lease_t lease = {0};
    storage_service_info_t info = {0};
    meet_note_t note = MEET_NO_CARD;
    if (storage_service_acquire(&lease) == ESP_OK) {
        note = storage_service_get_info(&info) == ESP_OK && info.free_bytes < ROOM_BYTES ? MEET_FULL : record();
        storage_service_release(&lease);
    }
    s_level = 0;
    s_note = note;
    if (note == MEET_BATTERY || note == MEET_CARD || note == MEET_AUDIO) box_power_wake();   // nobody stopped it: show it
    ve_set_aside(false);
    s_state = MEET_IDLE;
    meeting_upload_look();
    vTaskDelete(NULL);
}

bool meeting_start(void)
{
    portENTER_CRITICAL(&s_mux);
    const bool free_now = s_state == MEET_IDLE;
    if (free_now) s_state = MEET_STARTING;
    portEXIT_CRITICAL(&s_mux);
    if (!free_now) return false;
    int pct, mv;
    bool charging = false;
    meet_note_t note = MEET_OK;
    if (box_ota_busy() || box_setup_active()) note = MEET_UPDATE;
    else if (box_battery_get(&pct, &mv, &charging) && pct >= 0 && pct < BAT_START_PCT && !charging) note = MEET_BATTERY;
    else if (!ve_set_aside(true)) note = MEET_BUSY;
    if (note == MEET_OK) {
        s_stop = s_enc_done = false;
        s_seconds = s_busy_us = s_worst_us = s_clipped = 0;
        s_level = s_peak = 0;
        if (!s_packets) s_packets = xMessageBufferCreateWithCaps(BUFFER_BYTES, MALLOC_CAP_SPIRAM);
        if (s_packets) xMessageBufferReset(s_packets);
        // internal stack: file system and SD driver
        if (!s_packets || xTaskCreatePinnedToCore(meeting_task, "meeting", 5120, NULL, 4, NULL, 0) != pdPASS) {
            ve_set_aside(false);
            note = MEET_AUDIO;
        }
    }
    s_note = note;
    if (note != MEET_OK) {
        ESP_LOGW(TAG, "not started (%d)", note);
        s_seconds = 0;
        s_state = MEET_IDLE;
    }
    return note == MEET_OK;
}

void meeting_stop(void) { s_stop = true; }

void meeting_get(meet_status_t *out)
{
    *out = (meet_status_t){.state = s_state, .note = s_note, .seconds = s_seconds, .level = s_level};
}
