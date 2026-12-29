#include "touch_feed.h"

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "touch_queue.h"

#define LIFTED_MS 40   // the chip loses a moving finger for a moment now and then

static const char *TAG = "touch";
static esp_lcd_touch_handle_t s_touch;
static TaskHandle_t s_task;
static touch_queue_t s_queue;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void IRAM_ATTR on_interrupt(esp_lcd_touch_handle_t touch, void *ctx)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);
    portYIELD_FROM_ISR(woken);
}

static bool finger(int *x, int *y)
{
    for (int i = 0; i < 3; i++) {
        esp_lcd_touch_point_data_t p[1] = {0};
        uint8_t n = 0;
        if (esp_lcd_touch_read_data(s_touch) == ESP_OK && esp_lcd_touch_get_data(s_touch, p, &n, 1) == ESP_OK) {
            *x = p[0].x;
            *y = p[0].y;
            return n > 0;
        }
        vTaskDelay(pdMS_TO_TICKS(5));   // unreadable is not the same as lifted
    }
    return false;
}

static void put(bool down, int x, int y)
{
    const uint32_t ms = now_ms();
    portENTER_CRITICAL(&s_lock);
    touch_put(&s_queue, down, x, y, ms);
    portEXIT_CRITICAL(&s_lock);
}

static void touch_task(void *arg)
{
    bool down = false, lost = false;
    uint32_t lost_at = 0;
    int gaps = 0;
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        if (lost) {
            const uint32_t gone = now_ms() - lost_at;
            wait = gone < LIFTED_MS ? pdMS_TO_TICKS(LIFTED_MS - gone) : 0;
        }
        const bool news = ulTaskNotifyTake(pdTRUE, wait) > 0;
        int x = 0, y = 0;
        if (news && finger(&x, &y)) {
            if (lost) gaps++;
            down = true;
            lost = false;
            put(true, x, y);
        } else if (news && down && !lost) {
            lost = true;
            lost_at = now_ms();
        }
        if (lost && now_ms() - lost_at >= LIFTED_MS) {
            put(false, 0, 0);
            if (gaps) ESP_LOGI(TAG, "%d gaps bridged", gaps);   // no positions: could be a password
            down = lost = false;
            gaps = 0;
        }
    }
}

static void read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    touch_point_t p;
    bool fresh;
    const uint32_t ms = now_ms();
    portENTER_CRITICAL(&s_lock);
    const bool more = touch_get(&s_queue, ms, &p, &fresh);
    portEXIT_CRITICAL(&s_lock);
    data->point.x = p.x;
    data->point.y = p.y;
    data->state = p.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->continue_reading = more;
    if (fresh) data->timestamp = lv_tick_get() - (ms - p.ms);   // when it happened: tells long from short presses
}

lv_indev_t *touch_feed_register(lv_display_t *display, esp_lcd_touch_handle_t touch)
{
    if (!touch) {   // the surface wants something to point with: it never presses
        ESP_LOGE(TAG, "no touch chip, only the keys work");
        if (esp_lv_adapter_lock(-1) != ESP_OK) return NULL;
        lv_indev_t *none = lv_indev_create();
        if (none) {
            lv_indev_set_type(none, LV_INDEV_TYPE_POINTER);
            lv_indev_set_display(none, display);
            lv_indev_set_read_cb(none, read_cb);
        }
        esp_lv_adapter_unlock();
        return none;
    }
    s_touch = touch;
    // Only I2C, no flash access: the stack can live in PSRAM
    if (xTaskCreatePinnedToCoreWithCaps(touch_task, "touch", 4096, NULL, 6, &s_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM) != pdPASS) return NULL;
    esp_lv_adapter_touch_config_t cfg = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display, touch);
    cfg.callbacks.on_interrupt = on_interrupt;
    lv_indev_t *indev = esp_lv_adapter_register_touch(&cfg);
    if (indev) lv_indev_set_read_cb(indev, read_cb);
    return indev;
}
