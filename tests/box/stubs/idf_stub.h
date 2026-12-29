// Stand-in for the parts of ESP-IDF that voice_engine.c and rec_queue.c need: a clock that only runs while the code
// waits, audio to nowhere, NVS as files and a fake server (see sim.c).
#pragma once
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define BIT(n) (1u << (n))
#define BIT0 BIT(0)
#define BIT1 BIT(1)
#define BIT2 BIT(2)
#define BIT3 BIT(3)
#define BIT4 BIT(4)
#define BIT5 BIT(5)
#define RTC_DATA_ATTR __attribute__((section("rtc_data")))   // sim_boot carries it over a deep sleep, and only over that
#define EXT_RAM_NOINIT_ATTR
void sim_log(char lvl, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
typedef enum { ESP_LOG_ERROR = 1 } esp_log_level_t;
#define esp_log_level_set(t, l) ((void)(l))
#define ESP_LOGI(tag, ...) sim_log('I', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) sim_log('W', tag, __VA_ARGS__)
#define ESP_LOGE(tag, ...) sim_log('E', tag, __VA_ARGS__)
typedef int (*vprintf_like_t)(const char *, va_list);
vprintf_like_t esp_log_set_vprintf(vprintf_like_t f);
void sim_trace(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define VE_TRACE(...) sim_trace(__VA_ARGS__)

// time
int64_t esp_timer_get_time(void);
time_t sim_time(time_t *t);
#define time(x) sim_time(x)
void sim_advance(int64_t us);

// FreeRTOS
typedef uint32_t TickType_t, EventBits_t;
typedef int BaseType_t;
typedef struct sim_ev { EventBits_t bits; } *EventGroupHandle_t;
typedef void *SemaphoreHandle_t, *TaskHandle_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
#define portMAX_DELAY 0xffffffffu
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define vTaskDelay(t) sim_advance((int64_t)(t) * 1000)
#define xTaskGetTickCount() ((TickType_t)(esp_timer_get_time() / 1000))
EventGroupHandle_t xEventGroupCreate(void);
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t b);
EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t b);
EventBits_t xEventGroupGetBits(EventGroupHandle_t g);
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t b, int clear, int all, TickType_t wait);
#define xSemaphoreCreateMutex() ((SemaphoreHandle_t)1)
#define xSemaphoreCreateBinary() ((SemaphoreHandle_t)1)
#define xSemaphoreTake(s, t) ((void)(s), (void)(t), pdTRUE)
#define xSemaphoreGive(s) ((void)(s))
int sim_task_create(void (*fn)(void *), const char *name, TaskHandle_t *out);
#define xTaskCreatePinnedToCore(fn, name, st, arg, prio, h, core) sim_task_create(fn, name, h)
#define xTaskCreatePinnedToCoreWithCaps(fn, name, st, arg, prio, h, core, caps) sim_task_create(fn, name, h)
uint32_t sim_notify_take(void);
#define ulTaskNotifyTake(a, b) sim_notify_take()
void sim_notify(TaskHandle_t t);
#define xTaskNotifyGive(t) sim_notify(t)
TaskHandle_t sim_current_task(void);
#define xTaskGetCurrentTaskHandle() sim_current_task()

// Speicher, System
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_calloc(k, n, c) calloc(k, n)
#define heap_caps_realloc(p, n, c) realloc(p, n)
void esp_fill_random(void *b, size_t n);
typedef enum { ESP_RST_POWERON = 1, ESP_RST_PANIC = 4, ESP_RST_DEEPSLEEP = 8, ESP_RST_BROWNOUT = 9 } esp_reset_reason_t;
esp_reset_reason_t esp_reset_reason(void);

// NVS
typedef int nvs_handle_t;
#define NVS_READONLY 0
#define NVS_READWRITE 1
esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h);
void nvs_close(nvs_handle_t h);
esp_err_t nvs_commit(nvs_handle_t h);
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *len);
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t len);
esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *len);
esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v);
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v);
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v);
esp_err_t nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v);
esp_err_t nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v);
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k);

// WLAN
typedef struct { struct { uint32_t addr; } ip; } esp_netif_ip_info_t;
typedef struct esp_netif esp_netif_t;
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *k);
esp_err_t esp_netif_get_ip_info(esp_netif_t *n, esp_netif_ip_info_t *i);
typedef struct { uint8_t bssid[6]; int8_t rssi; uint8_t primary; } wifi_ap_record_t;
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *a);
#define WIFI_PS_NONE 0
#define WIFI_PS_MIN_MODEM 1
typedef int wifi_ps_type_t;
void sim_wifi_ps(int type);
int sim_wifi_ps_now(void);
extern int sim_wifi_ps_changes;
#define esp_wifi_get_ps(p) (*(p) = sim_wifi_ps_now(), ESP_OK)
#define esp_wifi_set_ps(x) sim_wifi_ps(x)

// HTTP
#define HTTP_METHOD_GET 0
#define ESP_ERR_HTTP_EAGAIN 0x7007
#define HTTP_METHOD_POST 1
typedef struct { const char *url; int method, timeout_ms, buffer_size, buffer_size_tx; } esp_http_client_config_t;
typedef struct sim_http *esp_http_client_handle_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c);
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v);
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t c, const char *d, int n);
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int ms);
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len);
int esp_http_client_write(esp_http_client_handle_t c, const char *d, int n);
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c);
int64_t esp_http_client_get_content_length(esp_http_client_handle_t c);
int esp_http_client_get_status_code(esp_http_client_handle_t c);
int esp_http_client_read(esp_http_client_handle_t c, char *b, int n);
int esp_http_client_read_response(esp_http_client_handle_t c, char *b, int n);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c);
esp_err_t esp_http_client_perform(esp_http_client_handle_t c);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c);

// Audio
#define BSP_EXTRA_AUDIO_OWNER_VOICE 1
#define CODEC_DEFAULT_BIT_WIDTH 16
#define BSP_EXTRA_ES7210_TDM_ALL_SLOTS_MASK 15
#define BSP_EXTRA_ES7210_PHYSICAL_FRONT_MIC_MASK 5
esp_err_t bsp_extra_audio_session_acquire(int o);
void bsp_extra_audio_session_release(int o);
#define bsp_extra_codec_init() ESP_OK
#define bsp_extra_codec_set_voice_fs(...) ESP_OK
#define bsp_extra_codec_dev_stop() ((void)0)
esp_err_t bsp_extra_i2s_read(void *b, size_t n, size_t *got, uint32_t to);
esp_err_t bsp_extra_i2s_write(const void *b, size_t n, size_t *done, uint32_t to);
// there is no MP3 in the test: the fake server delivers WAV
typedef int esp_audio_err_t;
typedef void *esp_audio_simple_dec_handle_t;
typedef struct { int dec_type; } esp_audio_simple_dec_cfg_t;
typedef struct { uint32_t sample_rate; uint8_t bits_per_sample, channel; } esp_audio_simple_dec_info_t;
typedef struct { uint8_t *buffer; uint32_t len; bool eos; uint32_t consumed; } esp_audio_simple_dec_raw_t;
typedef struct { uint8_t *buffer; uint32_t len, needed_size, decoded_size; } esp_audio_simple_dec_out_t;
#define ESP_AUDIO_SIMPLE_DEC_TYPE_MP3 1
#define ESP_AUDIO_TYPE_MP3 1
#define ESP_AUDIO_ERR_OK 0
#define ESP_AUDIO_ERR_BUFF_NOT_ENOUGH 1
// MP3 is not decoded: 0.1 s of silence for every 500 bytes
#define esp_audio_simple_dec_open(c, d) ((void)(c), (void)(d), 0)
#define esp_audio_simple_dec_process(d, r, o) ((r)->consumed = (r)->len < 500 ? (r)->len : 500, \
    memset((o)->buffer, 0, 4800), (o)->decoded_size = 4800, 0)
#define esp_audio_simple_dec_get_info(d, i) ((i)->sample_rate = 24000, (i)->bits_per_sample = 16, (i)->channel = 1, 0)
#define esp_audio_simple_dec_close(d) ((void)(d))
#define esp_audio_dec_check_audio_type(t) 0
#define esp_mp3_dec_register() ((void)0)

// card, battery
typedef struct { int x; } storage_service_lease_t;
esp_err_t storage_service_acquire(storage_service_lease_t *l);
void storage_service_release(storage_service_lease_t *l);
bool box_battery_get(int *pct, int *mv, bool *chg);
