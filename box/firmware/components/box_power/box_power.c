// Kiste: saving power.
//
// Display: dimmed after 20 s of rest (10 %), off after 60 s (40 s / 2 min on the USB cable).
// It stays bright while the voice app is working or an update is running.
// Display off = brightness 0 + panel off + LVGL paused; touch does nothing then.
// Waking: side key (box_power_wake from the voice app) or PWR short (AXP2101, polled).
// PWR short with a bright display switches it off at once (as on a phone).
// Deep sleep: after 60 s of rest as well, 2 min on the USB cable (the AXP2101 goes on charging, the box then uses none of it).
// Open answers and recordings delay it by up to 5 min (s_hold_cb), later answers are caught up after waking up.
// All three keys wake it up. PWR through a transistor on GPIO16, not through the AXP2101: its IRQ output is not connected.

#include "box_power.h"
#include "box_tune.h"

#include <stdatomic.h>
#include <string.h>
#include <time.h>

#include "box_service.h"
#include "bsp/esp-bsp.h"
#include "bsp_board_extra.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/rtc_io.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_lv_adapter.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "storage_service.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "box_power";

#define KEY_GPIO          GPIO_NUM_18
#define HOME_GPIO         GPIO_NUM_0   // left key (BOOT), wakes as well
#define PWR_GPIO          GPIO_NUM_16  // middle key (PWR), only to wake up: high while pressed, the other two are low then
#define DIM_PERCENT       cfg_tune(TUNE_dim_brightness)   // the times come from cfg_screen_times (dark, but Wi-Fi on: ~40 mA)
#define USB_FACTOR        2            // twice as long on the cable
#define LOOP_MS           100

#define AXP_ADDR          0x34
#define AXP_STATUS1       0x00         // Bit 5: VBUS (USB) is there
#define AXP_IRQ_EN0       0x40         // three registers each: what may pull the IRQ line, what has happened
#define AXP_IRQ_EN1       0x41
#define AXP_IRQ_ST0       0x48
#define AXP_IRQ_ST1       0x49         // bit 3: PWR pressed shortly
#define AXP_PKEY_SHORT    (1u << 3)
#define AXP_ICC           0x62         // charging current, bits 4:0: 4 = 100 mA ... 8 = 200 mA, above that in steps of 100 mA
#define AXP_ICC_MASK      0x1f
#define AXP_PWRON_TIME    0x27         // bits 5:4 switching off (0 = hold for 4 s), bits 1:0 switching on (0 = 128 ms)
#define AXP_ICC_200MA     8            // 0.5 C for the 400 mAh battery
#define AXP_VBAT_H        0x34         // battery voltage in mV, 14 bits (0x34 bits 5:0, 0x35)
#define AXP_PERCENT       0xA4         // battery level in %

#define ES8311_ADDR       0x18         // codec of the speaker
#define ES7210_ADDR       0x40         // converter of the microphones
#define IMU_ADDR          0x6B         // QMI8658
#define TOUCH_ADDR        0x5A         // CST9217

// Pins held during deep sleep (average over a night: without amplifier/touch ~20-25 mA, with them ~12 mA)
#define PA_GPIO           GPIO_NUM_46  // amplifier, board default: on (high, pull-up)
#define TOUCH_RST_GPIO    GPIO_NUM_40  // CST9217: high, or it would wake up. Low if it did not take the command to sleep: then at least it does not scan
#define LCD_RST_GPIO      GPIO_NUM_39  // CO5300: high, a pulse wakes it from deep standby
#define LCD_CS_GPIO       GPIO_NUM_12  // high: nobody talks to it, whatever the other lines do
// I2S outputs to the codecs (MCLK, BCLK, WS, DOUT): hold low instead of floating
static const gpio_num_t I2S_OUT_GPIOS[] = {GPIO_NUM_42, GPIO_NUM_9, GPIO_NUM_45, GPIO_NUM_8};
// The same for the clock and the four data lines of the display
static const gpio_num_t LCD_BUS_GPIOS[] = {GPIO_NUM_38, GPIO_NUM_4, GPIO_NUM_5, GPIO_NUM_6, GPIO_NUM_7};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static SemaphoreHandle_t s_lock;       // one change of state at a time
static _Atomic int s_screen = BOX_SCREEN_ON;
static int64_t s_last_activity_us;
static int s_user_brightness = 100;
static bool (*s_busy_cb)(void);
static void (*s_off_cb)(void);     // the display has just gone off (with LVGL lock, panel already dark)
static bool (*s_hold_cb)(void);   // true = no deep sleep yet (queue, at most 5 min)
static i2c_master_dev_handle_t s_axp;
static bool s_usb;
static bool s_woke_by_key;
static bool s_woke_by_pwr;
static bool s_start_dark;          // woken by the side key or by itself
static volatile bool s_alone, s_alone_done;   // see box_power_alone
static int (*s_alarm_cb)(void);    // see box_power_set_alarm_cb
#define ALONE_US (60LL * 1000000)  // without Wi-Fi or server: then back to sleep
static int s_charge_ma = -1;       // charging current as set in the AXP2101 (read back after setting)
static bool s_keep_dark;           // an answer came while the box was dark (gong): stay dark while reading out until somebody uses it
static void (*s_home_cb)(void);    // BOOT key: start screen (StartScreen)
static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;

// ------------------------------------------------------------------ AXP2101

// steps while falling asleep (AXP data register 0x04, kept as long as there is a battery)
#define AXP_SLEEP_STEP    0x04
enum { SLEEP_STEP_START = 1, SLEEP_STEP_DISPLAY, SLEEP_STEP_WIFI, SLEEP_STEP_CODEC, SLEEP_STEP_PINS, SLEEP_STEP_IMU,
       SLEEP_STEP_LOG, SLEEP_STEP_SDCARD, SLEEP_STEP_SLEEP };

static esp_err_t axp_read(uint8_t reg, uint8_t *val)
{
    return s_axp ? i2c_master_transmit_receive(s_axp, &reg, 1, val, 1, 100) : ESP_ERR_INVALID_STATE;
}

static esp_err_t axp_write(uint8_t reg, uint8_t val)
{
    const uint8_t buf[2] = {reg, val};
    return s_axp ? i2c_master_transmit(s_axp, buf, 2, 100) : ESP_ERR_INVALID_STATE;
}

static void axp_init(void)
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) {
        ESP_LOGW(TAG, "no I2C: PWR key and USB detection are missing");
        return;
    }
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP_ADDR,
        .scl_speed_hz = 400000,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_axp) != ESP_OK) {
        s_axp = NULL;
        ESP_LOGW(TAG, "AXP2101 not reachable");
        return;
    }
    uint8_t en = 0;
    if (axp_read(AXP_IRQ_EN1, &en) == ESP_OK) {
        axp_write(AXP_IRQ_EN1, en | AXP_PKEY_SHORT);
    }
    axp_write(AXP_IRQ_ST1, AXP_PKEY_SHORT);   // discard an old key press
    // Where did the last deep sleep get stuck? (step mark in the AXP, survives PWR off/on, too)
    uint8_t step = 0;
    if (axp_read(AXP_SLEEP_STEP, &step) == ESP_OK && step) {
        const esp_reset_reason_t rr = esp_reset_reason();
        if (rr == ESP_RST_DEEPSLEEP) {
            ESP_LOGI(TAG, "deep sleep was fine (step %u)", step);
        } else if (step >= SLEEP_STEP_SLEEP) {
            ESP_LOGE(TAG, "deep sleep: fell asleep but did not wake up (step %u, reset reason %d)", step, rr);
        } else {
            ESP_LOGE(TAG, "deep sleep: preparation got stuck at step %u (reset reason %d)", step, rr);
        }
        axp_write(AXP_SLEEP_STEP, 0);
    }
    uint8_t pt = 0;
    if (axp_read(AXP_PWRON_TIME, &pt) == ESP_OK) {
        axp_write(AXP_PWRON_TIME, pt & ~0x30);   // hold PWR for 4 s = completely off (board default: 6 s)
    }

    // Charging current: the factory setting gave only ~80 mA net (1 % in 3 min); only raise it, never lower it
    uint8_t icc = 0;
    if (axp_read(AXP_ICC, &icc) == ESP_OK) {
        uint8_t cur = icc & AXP_ICC_MASK;
        if (cur < AXP_ICC_200MA) {
            axp_write(AXP_ICC, (icc & ~AXP_ICC_MASK) | AXP_ICC_200MA);
        }
        uint8_t now = 0;
        axp_read(AXP_ICC, &now);
        ESP_LOGI(TAG, "charging current register: was 0x%02x, now 0x%02x", cur, now & AXP_ICC_MASK);
        uint8_t v = now & AXP_ICC_MASK;
        s_charge_ma = v <= 8 ? v * 25 : 200 + (v - 8) * 100;
    }
}

static bool axp_take_pkey_short(void)
{
    uint8_t st = 0;
    if (axp_read(AXP_IRQ_ST1, &st) != ESP_OK || !(st & AXP_PKEY_SHORT)) {
        return false;
    }
    axp_write(AXP_IRQ_ST1, AXP_PKEY_SHORT);   // write 1 = clear
    return true;
}

static void axp_poll_usb(void)
{
    uint8_t st = 0;
    if (axp_read(AXP_STATUS1, &st) == ESP_OK) {
        bool usb = (st & (1u << 5)) != 0;
        if (usb != s_usb) {
            ESP_LOGI(TAG, "%s", usb ? "on USB power" : "on battery");
            s_usb = usb;
        }
    }
}

// ------------------------------------------------------------------ Display

// Panel commands only under the LVGL lock: otherwise they get mixed up with image transfers.
static void panel_brightness(int percent)
{
    if (esp_lv_adapter_lock(1000) == ESP_OK) {
        bsp_display_brightness_set(percent);
        esp_lv_adapter_unlock();
    }
}

static void screen_dim(void)
{
    int cur = bsp_display_brightness_get();
    if (cur > DIM_PERCENT) {
        s_user_brightness = cur;
    }
    panel_brightness(cur < DIM_PERCENT ? cur : DIM_PERCENT);
    s_screen = BOX_SCREEN_DIM;
    ESP_LOGI(TAG, "display dimmed");
}

static void screen_off(void)
{
    if (s_screen == BOX_SCREEN_ON) {
        int cur = bsp_display_brightness_get();
        if (cur > DIM_PERCENT) {
            s_user_brightness = cur;
        }
    }
    if (esp_lv_adapter_lock(1000) == ESP_OK) {
        bsp_display_brightness_set(0);
        if (s_panel) {
            esp_lcd_panel_disp_on_off(s_panel, false);
        }
        if (s_off_cb) {
            s_off_cb();
        }
        esp_lv_adapter_unlock();
    }
    esp_lv_adapter_pause(2000);   // no drawing, no reading of the touch
    s_screen = BOX_SCREEN_OFF;
    ESP_LOGI(TAG, "display off");
}

static void screen_on(void)
{
    int was = s_screen;
    s_alone = false;
    if (was == BOX_SCREEN_OFF) {
        esp_lv_adapter_resume();
        if (esp_lv_adapter_lock(1000) == ESP_OK) {
            lv_display_trigger_activity(NULL);
            lv_obj_invalidate(lv_screen_active());
            if (s_panel) {
                esp_lcd_panel_disp_on_off(s_panel, true);
            }
            esp_lv_adapter_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(60));   // first draw a picture, then light on
    }
    if (was != BOX_SCREEN_ON) {
        panel_brightness(s_user_brightness);
        ESP_LOGI(TAG, "display on");
    }
    s_screen = BOX_SCREEN_ON;
}

// ------------------------------------------------------------------ Tiefschlaf

// Battery level when falling asleep, survives deep sleep in RTC memory. The AXP2101 cannot measure current;
// so after every wake-up the log says what the sleep has cost.
#define SLEEP_STATS_MAGIC 0x534c5031u
static RTC_DATA_ATTR struct {
    uint32_t magic;
    int64_t at;
    int pct, mv;
} s_sleep_stats;

static bool battery_read(int *pct, int *mv)
{
    uint8_t p = 0, h = 0, l = 0;
    if (axp_read(AXP_PERCENT, &p) != ESP_OK || axp_read(AXP_VBAT_H, &h) != ESP_OK ||
        axp_read(AXP_VBAT_H + 1, &l) != ESP_OK) {
        return false;
    }
    *pct = p;
    *mv = (h & 0x3f) << 8 | l;
    return true;
}

static void sleep_stats_save(void)
{
    s_sleep_stats.magic = 0;
    if (battery_read(&s_sleep_stats.pct, &s_sleep_stats.mv)) {
        s_sleep_stats.at = time(NULL);
        s_sleep_stats.magic = SLEEP_STATS_MAGIC;
    }
}

static void sleep_stats_report(void)
{
    int pct, mv;
    if (esp_reset_reason() == ESP_RST_DEEPSLEEP && s_sleep_stats.magic == SLEEP_STATS_MAGIC && battery_read(&pct, &mv)) {
        ESP_LOGI(TAG, "slept: %d min, battery %d %% -> %d %%, %d mV -> %d mV%s",
                 (int)((time(NULL) - s_sleep_stats.at) / 60), s_sleep_stats.pct, pct, s_sleep_stats.mv, mv,
                 s_usb ? " (on the cable)" : "");
    }
    s_sleep_stats.magic = 0;
}

typedef struct {
    uint8_t reg, val;
} reg_val_t;

// Writes registers of a chip on the shared I2C bus; errors are only reported.
static esp_err_t chip_write(const char *name, uint8_t addr, const reg_val_t *seq, size_t n)
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 400000,
    };
    i2c_master_dev_handle_t dev = NULL;
    esp_err_t err = bus ? i2c_master_bus_add_device(bus, &cfg, &dev) : ESP_ERR_INVALID_STATE;
    // According to its driver the ES8311 sometimes misses the first access: up to 3 attempts per register, and an
    // error does not stop the others (otherwise the reference would stay on all night)
    for (size_t i = 0; dev && i < n; i++) {
        const uint8_t buf[2] = {seq[i].reg, seq[i].val};
        esp_err_t e = ESP_FAIL;
        for (int k = 0; k < 3 && e != ESP_OK; k++) {
            e = i2c_master_transmit(dev, buf, sizeof(buf), 50);
        }
        if (e != ESP_OK) {
            err = e;
        }
    }
    if (dev) {
        i2c_master_bus_rm_device(dev);
    }
    ESP_LOGI(TAG, "%s to sleep: %s", name, esp_err_to_name(err));
    return err;
}

// Switch the codecs off completely. On closing, the driver leaves reference and bias of the ES8311 on
// (register 0x0D = 0x09; with the reference running the sister board AMOLED-2.06 draws ~12 mA in deep sleep,
// waveshareteam/ESP32-S3-Touch-AMOLED-2.06#6) and the ES7210 switched on if nothing was recorded since the
// start. At the next start the driver resets both chips and sets them up again.
static void codecs_sleep(void)
{
    static const reg_val_t es8311[] = {   // order as in es8311_power_down() of the driver
        {0x32, 0x00}, {0x17, 0x00}, {0x0E, 0xFF}, {0x12, 0x02}, {0x14, 0x00}, {0x0D, 0xFA}, {0x15, 0x00}, {0x02, 0x10},
        {0x00, 0x00}, {0x00, 0x1F}, {0x01, 0x30}, {0x01, 0x00}, {0x45, 0x00}, {0x0D, 0xFC}, {0x02, 0x00},
    };
    static const reg_val_t es7210[] = {   // as in es7210_stop() of the driver
        {0x47, 0xFF}, {0x48, 0xFF}, {0x49, 0xFF}, {0x4A, 0xFF}, {0x4B, 0xFF},
        {0x4C, 0xFF}, {0x40, 0xC0}, {0x01, 0x7F}, {0x06, 0x07},
    };
    chip_write("ES8311", ES8311_ADDR, es8311, sizeof(es8311) / sizeof(es8311[0]));
    chip_write("ES7210", ES7210_ADDR, es7210, sizeof(es7210) / sizeof(es7210[0]));
}

// QMI8658: CTRL7 = 0 switches off accelerometer/gyro, CTRL1 (default 0x20) bit 0 the oscillator, too.
static void imu_sleep(void)
{
    static const reg_val_t seq[] = {{0x08, 0x00}, {0x02, 0x21}};
    chip_write("IMU", IMU_ADDR, seq, sizeof(seq) / sizeof(seq[0]));
}

static bool s_touch_sleeps;

// The touch chip only listens for sure after a reset. From its sleep only the next one wakes it:
// box_power_release_sleep_holds.
static void touch_sleep(void)
{
    static const reg_val_t command[] = {{0xD1, 0x01}}, sleep[] = {{0xD1, 0x05}};
    gpio_set_level(TOUCH_RST_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(TOUCH_RST_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
    if (chip_write("touch, command mode,", TOUCH_ADDR, command, 1) != ESP_OK) return;
    vTaskDelay(pdMS_TO_TICKS(10));
    s_touch_sleeps = chip_write("touch", TOUCH_ADDR, sleep, 1) == ESP_OK;
}

// Its IRQ line has a pull-up and goes nowhere: a message that nobody fetches would draw 0.3 mA all night. axp_init allows the PWR key again.
static void axp_quiet(void)
{
    for (int i = 0; i < 3; i++) {
        axp_write(AXP_IRQ_EN0 + i, 0);
        axp_write(AXP_IRQ_ST0 + i, 0xff);
    }
}

static void hold_pin(gpio_num_t pin, int level)
{
    gpio_reset_pin(pin);                          // detach from I2S or the like (switches the pull-up on)
    gpio_set_pull_mode(pin, GPIO_FLOATING);       // otherwise it would draw ~70 uA at every pin held low
    gpio_set_level(pin, level);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_hold_en(pin);
}

// Hold the pins for deep sleep (box_power_release_sleep_holds releases them at the start)
static void sleep_pins(void)
{
    gpio_set_level(PA_GPIO, 0);                    // amplifier off
    gpio_set_pull_mode(PA_GPIO, GPIO_FLOATING);
    gpio_hold_en(PA_GPIO);
    hold_pin(TOUCH_RST_GPIO, s_touch_sleeps);
    gpio_set_level(LCD_RST_GPIO, 1);
    gpio_hold_en(LCD_RST_GPIO);
    for (size_t i = 0; i < COUNT(I2S_OUT_GPIOS); i++) hold_pin(I2S_OUT_GPIOS[i], 0);
    hold_pin(LCD_CS_GPIO, 1);                      // first, then the lines it listens to
    for (size_t i = 0; i < COUNT(LCD_BUS_GPIOS); i++) hold_pin(LCD_BUS_GPIOS[i], 0);
    gpio_deep_sleep_hold_en();
}

static void sleep_now(void)
{
    rtc_gpio_pullup_en(KEY_GPIO);
    rtc_gpio_pulldown_dis(KEY_GPIO);
    rtc_gpio_pullup_en(HOME_GPIO);
    rtc_gpio_pulldown_dis(HOME_GPIO);
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);   // keep the pull-ups during sleep
    // side key: wake up dark and record at once; BOOT: wake up normally (display on, home)
    esp_sleep_enable_ext1_wakeup_io((1ULL << KEY_GPIO) | (1ULL << HOME_GPIO), ESP_EXT1_WAKEUP_ANY_LOW);
    // PWR: like BOOT. EXT1 has one level for all its pins, so this one goes over EXT0. Only if the line is low now:
    // otherwise (key held, or a board without this line) the box would wake up again at once, all night long
    rtc_gpio_init(PWR_GPIO);
    rtc_gpio_set_direction(PWR_GPIO, RTC_GPIO_MODE_INPUT_ONLY);
    rtc_gpio_pullup_dis(PWR_GPIO);
    rtc_gpio_pulldown_en(PWR_GPIO);
    esp_rom_delay_us(100);
    if (rtc_gpio_get_level(PWR_GPIO) == 0) esp_sleep_enable_ext0_wakeup(PWR_GPIO, 1);
    esp_deep_sleep_start();
}

// Emergency brake: if the preparation (card, I2C, Wi-Fi) hangs, sleep anyway. Otherwise the box stays awake
// but deaf: the task that hangs here also serves PWR and the keys (only off/on helped then).
static void sleep_watchdog(void *arg)
{
    ESP_LOGE(TAG, "preparation for deep sleep is stuck, sleeping anyway");
    sleep_pins();   // maybe not reached yet: otherwise amplifier and touch would draw 20 mA all night
    sleep_now();
}

static void deep_sleep(void)
{
    if (gpio_get_level(KEY_GPIO) == 0 || gpio_get_level(HOME_GPIO) == 0) {
        return;   // key pressed: would wake up again at once
    }
    const int alarm = s_alarm_cb ? s_alarm_cb() : 0;
    if (alarm > 0) esp_sleep_enable_timer_wakeup((uint64_t)alarm * 1000000);
    ESP_LOGW(TAG, "deep sleep, any key wakes me up%s", alarm > 0 ? ", or the alarm" : "");
    if (alarm > 0) ESP_LOGI(TAG, "alarm in %d s", alarm);
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_START);
    static esp_timer_handle_t s_wd;
    const esp_timer_create_args_t wd_args = {.callback = sleep_watchdog, .name = "sleep_wd"};
    if (s_wd || esp_timer_create(&wd_args, &s_wd) == ESP_OK) esp_timer_start_once(s_wd, 8 * 1000000);
    if (esp_lv_adapter_lock(1000) == ESP_OK && s_io) {
        // CO5300 over QSPI: command in the middle byte (like brightness 0x51)
        esp_lcd_panel_io_tx_param(s_io, 0x02001000, NULL, 0);   // Sleep In
        vTaskDelay(pdMS_TO_TICKS(150));
        // Deep standby: 3 instead of 135 uA, and nothing in the module is asked for its voltages any more. The picture is gone then,
        // only the reset pin wakes it: both happens at every start anyway
        esp_lcd_panel_io_tx_param(s_io, 0x02004F00, (const uint8_t[]){1}, 1);
        esp_lv_adapter_unlock();
    }
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_DISPLAY);
    esp_wifi_disconnect();
    esp_wifi_stop();
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_WIFI);

    // Put everything to sleep that stays powered by the shared 3.3 V rail (DC1)
    bsp_extra_codec_dev_stop();                    // stop I2S, mute the codecs
    codecs_sleep();
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_CODEC);
    touch_sleep();                                 // before its reset pin is held
    sleep_pins();                                  // before the steps that may hang (I2C, card)
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_PINS);
    // ALDO1 (ES7210, analog part of the ES8311) stays on: without power the ES7210 would draw more through its
    // protection diodes from I2C pull-ups and I2S lines than switched off by register.
    imu_sleep();                                   // QMI8658 completely off (sensors + oscillator)
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_IMU);
    box_sdlog_flush();                             // last log lines to the card
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_LOG);
    // Lock the card and deselect it, but leave it mounted: after unmounting (SD host removed) many cards go on drawing
    // ~10 mA, after a normal access without clock only a fraction of it. All files are closed.
    const esp_err_t sd = storage_service_prepare_sleep(1500);
    ESP_LOGI(TAG, "microSD at rest: %s", esp_err_to_name(sd));
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_SDCARD);
    sleep_stats_save();
    axp_quiet();

    vTaskDelay(pdMS_TO_TICKS(50));   // let the log get out
    axp_write(AXP_SLEEP_STEP, SLEEP_STEP_SLEEP);
    sleep_now();
}

// ------------------------------------------------------------------ main loop

static void touch_activity(void)
{
    s_last_activity_us = esp_timer_get_time();
}

static bool updating(void)
{
    box_ota_progress_t ota = {0};
    box_ota_get_progress(&ota);
    return ota.active || ota.restarting;
}

static void power_task(void *arg)
{
    int tick = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
        int64_t now = esp_timer_get_time();

        if (++tick % 10 == 0) {
            axp_poll_usb();
        }
        bool pkey = (tick % 2 == 0) && axp_take_pkey_short();

        xSemaphoreTake(s_lock, portMAX_DELAY);

        // Somebody used the touch (LVGL remembers the last input; paused while off)
        if (s_screen != BOX_SCREEN_OFF && esp_lv_adapter_lock(50) == ESP_OK) {
            uint32_t inactive_ms = lv_display_get_inactive_time(NULL);
            esp_lv_adapter_unlock();
            int64_t t = now - (int64_t)inactive_ms * 1000;
            if (t > s_last_activity_us) {
                s_last_activity_us = t;
            }
        }

        if (pkey) {
            s_keep_dark = false;
            if (s_screen == BOX_SCREEN_ON) {   // also while reading out: the sound goes on
                screen_off();
                s_keep_dark = true;            // otherwise busy_cb would switch it on again at once
            } else {
                screen_on();
                touch_activity();
            }
        } else if (s_busy_cb && s_busy_cb()) {
            if (s_screen != BOX_SCREEN_ON && !(s_keep_dark && s_screen == BOX_SCREEN_OFF)) {
                screen_on();
            }
            touch_activity();
        } else if (updating()) {
            // Update over Wi-Fi: stay awake (no deep sleep), but do not switch the display on just for it.
            // If it is on, it stays on and shows the progress bar.
            if (s_screen == BOX_SCREEN_ON) touch_activity();
        } else if (s_alone) {
            if ((s_alone_done || now > ALONE_US) && !(s_hold_cb && s_hold_cb())) deep_sleep();
        } else {
            int dim, dark, sleep;
            cfg_screen_times(&dim, &dark, &sleep);
            const int64_t f = 1000 * (s_usb ? USB_FACTOR : 1);
            int64_t idle_ms = (now - s_last_activity_us) / 1000;
            if (s_screen == BOX_SCREEN_ON && idle_ms >= dim * f) {
                screen_dim();
            } else if (s_screen == BOX_SCREEN_DIM && idle_ms < dim * f) {
                screen_on();   // touch used
            } else if (s_screen == BOX_SCREEN_DIM && idle_ms >= dark * f) {
                screen_off();
            } else if (s_screen == BOX_SCREEN_OFF && idle_ms >= sleep * f &&   // also on the cable: the AXP goes on charging
                       !(s_hold_cb && s_hold_cb())) {   // saved recordings: send them first
                deep_sleep();
            }
        }

        xSemaphoreGive(s_lock);
    }
}

// ------------------------------------------------------------------ API

void box_power_set_off_cb(void (*cb)(void))
{
    s_off_cb = cb;
}

void box_power_set_hold_cb(bool (*cb)(void))
{
    s_hold_cb = cb;
}

void box_power_set_alarm_cb(int (*cb)(void))
{
    s_alarm_cb = cb;
}

bool box_power_alone(void)
{
    return s_alone;
}

void box_power_alone_done(void)
{
    s_alone_done = true;
}

void box_power_somebody(void)
{
    s_alone = false;
}

bool box_power_starts_dark(void)
{
    return s_start_dark;
}

void box_power_set_busy_cb(bool (*cb)(void))
{
    s_busy_cb = cb;
}

bool box_power_wake(void)
{
    if (!s_lock) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool was_off = s_screen == BOX_SCREEN_OFF;
    s_keep_dark = false;
    screen_on();
    touch_activity();
    xSemaphoreGive(s_lock);
    return was_off;
}

void box_power_dim_level(int percent)
{
    if (s_screen == BOX_SCREEN_DIM) {
        bsp_display_brightness_set(percent < s_user_brightness ? percent : s_user_brightness);
    }
}

int box_power_charge_ma(void)
{
    return s_charge_ma;
}

void box_power_keep_dark(void)
{
    if (s_screen == BOX_SCREEN_OFF) {
        s_keep_dark = true;
    }
}

box_screen_t box_power_screen(void)
{
    return (box_screen_t)s_screen;
}

bool box_power_woke_by_key(void)
{
    return s_woke_by_key;
}

void box_power_release_sleep_holds(void)
{
    // After deep sleep the pins still hold the sleep state: release them before display/audio start
    gpio_hold_dis(PA_GPIO);
    // The touch chip may still sleep, also after a restart. The board software looks for it before it resets it, and
    // without an answer there was no picture either
    gpio_set_level(TOUCH_RST_GPIO, 0);
    gpio_set_direction(TOUCH_RST_GPIO, GPIO_MODE_OUTPUT);
    gpio_hold_dis(TOUCH_RST_GPIO);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(TOUCH_RST_GPIO, 1);
    gpio_hold_dis(LCD_RST_GPIO);
    for (size_t i = 0; i < COUNT(I2S_OUT_GPIOS); i++) gpio_hold_dis(I2S_OUT_GPIOS[i]);
    gpio_hold_dis(LCD_CS_GPIO);
    for (size_t i = 0; i < COUNT(LCD_BUS_GPIOS); i++) gpio_hold_dis(LCD_BUS_GPIOS[i]);
    gpio_deep_sleep_hold_dis();
    // Only the side key counts as "woken by key" (start dark + record); BOOT starts normally
    s_woke_by_key = (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_EXT1)) != 0 &&
                    (esp_sleep_get_ext1_wakeup_status() & (1ULL << KEY_GPIO)) != 0;
    s_woke_by_pwr = (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_EXT0)) != 0;
    s_alone = !s_woke_by_pwr && !(esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_EXT1)) &&
              (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_TIMER)) != 0;
    s_start_dark = s_woke_by_key || s_alone;
    if (s_start_dark) {
        s_screen = BOX_SCREEN_OFF;   // already for the early start by key: counts as dark
        s_keep_dark = true;
    }
}

void box_power_start(void)
{
    if (s_lock) {
        return;
    }
    if (s_woke_by_key) {
        ESP_LOGI(TAG, "woken from deep sleep (side key): stays dark");
    } else if (s_start_dark) {
        ESP_LOGI(TAG, "woken from deep sleep by the alarm: stays dark");
    } else if (esp_reset_reason() == ESP_RST_DEEPSLEEP) {
        ESP_LOGI(TAG, "woken from deep sleep (%s key)", s_woke_by_pwr ? "PWR" : "BOOT");
    }
    rtc_gpio_deinit(KEY_GPIO);   // normal GPIOs again after deep sleep
    rtc_gpio_deinit(HOME_GPIO);
    rtc_gpio_deinit(PWR_GPIO);
    s_lock = xSemaphoreCreateMutex();
    bsp_display_get_handles(&s_panel, &s_io);
    s_user_brightness = bsp_display_brightness_get();
    if (s_user_brightness < 20) {
        s_user_brightness = s_start_dark ? 70 : 100;   // started dark: default brightness for later
    }
    if (s_start_dark) {
        s_screen = BOX_SCREEN_ON;   // screen_off() does panel off + LVGL pause
        screen_off();               // do not even show the display
        s_keep_dark = true;         // recording/answer run in the dark
    }
    axp_init();
    axp_poll_usb();
    sleep_stats_report();
    s_last_activity_us = esp_timer_get_time();
    if (xTaskCreate(power_task, "box_power", 4096, NULL, 4, NULL) != pdPASS)
        ESP_LOGE(TAG, "no memory: the PWR key does nothing, the display stays on");
    int dim, dark, sleep;
    cfg_screen_times(&dim, &dark, &sleep);
    ESP_LOGI(TAG, "running: dim %d s, off %d s, deep sleep %d s (battery)", dim, dark, sleep);
}

void box_power_set_home_cb(void (*cb)(void))
{
    s_home_cb = cb;
}

void box_power_go_home(void)
{
    if (s_home_cb) {
        s_home_cb();
    }
}
