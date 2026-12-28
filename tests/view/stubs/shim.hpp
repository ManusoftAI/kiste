#pragma once
// Just enough of ESP-IDF and Brookesia to compile the start screen and the voice app on the PC (film.cpp).
#include <cstdint>
#include <cstring>
#include <ctime>
#include "lvgl.h"
typedef int esp_err_t; typedef int portMUX_TYPE; typedef int gpio_num_t; typedef uint32_t nvs_handle_t;
#define ESP_OK 0
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define pdPASS 1
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
#define pdMS_TO_TICKS(x) (x)
#define ESP_UTILS_CHECK_FALSE_RETURN(x, r, ...) do { if (!(x)) return r; } while (0)
enum { GPIO_NUM_0 = 0, GPIO_NUM_18 = 18, GPIO_MODE_INPUT, GPIO_PULLUP_ENABLE, GPIO_PULLDOWN_DISABLE, GPIO_INTR_DISABLE };
struct gpio_config_t { uint64_t pin_bit_mask; int mode, pull_up_en, pull_down_en, intr_type; };
enum { NVS_READONLY, NVS_READWRITE };
struct wifi_ap_record_t { int8_t rssi; };
extern uint32_t film_ms;
extern time_t film_start;
static inline time_t film_time(time_t *) { return film_start + film_ms / 1000; }
#define time film_time
static inline int64_t esp_timer_get_time() { return (int64_t)film_ms * 1000; }
static inline int gpio_get_level(int) { return 1; }
static inline int gpio_config(const gpio_config_t *) { return 0; }
static inline void vTaskDelay(int) {}
static inline void vTaskDelete(void *) {}
static inline int xTaskCreate(void (*)(void *), const char *, int, void *, int, void *) { return pdPASS; }
typedef uint8_t StackType_t; typedef int StaticTask_t;
static inline void xTaskCreateStatic(void (*)(void *), const char *, int, void *, int, StackType_t *, StaticTask_t *) {}
static inline int nvs_flash_init() { return 0; }
static inline int nvs_open(const char *, int, nvs_handle_t *) { return -1; }
static inline int nvs_get_blob(nvs_handle_t, const char *, void *, size_t *) { return -1; }
static inline int nvs_set_blob(nvs_handle_t, const char *, const void *, size_t) { return -1; }
static inline int nvs_commit(nvs_handle_t) { return -1; }
static inline void nvs_close(nvs_handle_t) {}
static inline int bsp_extra_codec_init() { return 0; }
static inline int esp_lv_adapter_lock(int) { return 0; }
static inline void esp_lv_adapter_unlock() {}
static inline int esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap) { ap->rssi = -50; return ESP_OK; }

namespace esp_brookesia::systems {
namespace base {
class App;
struct Manager {
    enum class NavigateType { HOME, BACK };
    App *active = nullptr;
    App *getActiveApp() { return active; }
};
struct Context {
    enum class AppEventType { START };
    struct AppEventData { int id; AppEventType type; void *data; };
    Manager manager;
    Manager &getManager() { return manager; }
    void sendAppEvent(AppEventData *) {}
    void sendNavigateEvent(Manager::NavigateType) {}
};
class App {
public:
    App(const char *, const lv_image_dsc_t *, bool, bool, bool) {}
    virtual ~App() {}
    virtual bool run() { return true; }
    virtual bool back() { return true; }
    virtual bool close() { return true; }
    virtual bool init() { return true; }
    int getId() { return 1; }
    Context *getSystemContext() { return nullptr; }
    bool notifyCoreClosed() { return true; }
};
}
namespace phone {
using App = base::App;
struct Display {
    lv_obj_t *system = nullptr, *main = nullptr;
    lv_obj_t *getSystemScreenObject() { return system; }
    lv_obj_t *getMainScreen() { return main; }
};
struct Phone : base::Context {
    Display display;
    Display &getDisplay() { return display; }
};
}
}
