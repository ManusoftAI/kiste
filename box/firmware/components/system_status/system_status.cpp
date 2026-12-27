/*
 * SPDX-FileCopyrightText: 2026 Waveshare
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "system_status.hpp"

#include <algorithm>
#include <atomic>
#include <cinttypes>

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_brookesia.hpp"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <cctype>
#include <cstring>
#include <mutex>
#include <utility>
#include "box_battery.h"
#include "box_config.h"
#include "box_tune.h"
#include "box_power.h"
#include "wifi_retry.h"
#include "wifi_power.h"
#include "esp_netif.h"
// Kiste: switch "WireGuard" (Wi-Fi settings) = tunnel on/off now, in any Wi-Fi.
// On every change to another Wi-Fi its own setting counts (box_config, new networks: on). Switching counts for the
// current Wi-Fi until the next change (connecting again to the same network resets nothing). Only in RAM.
static bool s_wg_on;
static char s_wg_ssid[33];            // the Wi-Fi s_wg_on is for
static portMUX_TYPE s_wg_lock = portMUX_INITIALIZER_UNLOCKED;
extern "C" bool box_wg_enabled(void)
{
    wifi_ap_record_t ap = {};
    char cur[33] = {};
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        std::memcpy(cur, ap.ssid, 32);
    }
    if (cfg_wg() == nullptr) {
        return false;   // not set up: never wait for a tunnel
    }
    portENTER_CRITICAL(&s_wg_lock);
    const bool changed = cur[0] && std::strncmp(cur, s_wg_ssid, sizeof(s_wg_ssid)) != 0;
    portEXIT_CRITICAL(&s_wg_lock);
    const bool standard = changed && (cfg_net_flags(cur) & NET_TUNNEL);   // may read flash, not inside the lock
    portENTER_CRITICAL(&s_wg_lock);
    if (changed && std::strncmp(cur, s_wg_ssid, sizeof(s_wg_ssid)) != 0) {
        std::memcpy(s_wg_ssid, cur, sizeof(s_wg_ssid));
        s_wg_on = standard;
    }
    const bool on = s_wg_on;
    portEXIT_CRITICAL(&s_wg_lock);
    return on;
}
extern "C" void box_wg_notify(void);   // box_service.c: look at the tunnel again now
extern "C" bool box_ota_busy(void);    // box_service.c: update is loading or restarting
extern "C" void box_wg_set_enabled(bool on)
{
    (void)box_wg_enabled();             // take over the current Wi-Fi first, so that the choice counts for it
    portENTER_CRITICAL(&s_wg_lock);
    s_wg_on = on;
    portEXIT_CRITICAL(&s_wg_lock);
    ESP_LOGI("system_status", "WireGuard switch: %s", on ? "on" : "off");
    box_wg_notify();
}
// connected to the home Wi-Fi (there it is no obstacle that the network behind the tunnel is the Wi-Fi itself)
extern "C" bool box_wifi_at_home(void)
{
    wifi_ap_record_t ap = {};
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return false;
    }
    char ssid[33] = {};
    std::memcpy(ssid, ap.ssid, 32);
    return cfg_net_flags(ssid) & NET_HOME;
}

// Kiste: network chosen by hand in the settings, preferred until the restart (even over the
// home Wi-Fi). Otherwise the next reconnect would take the box back to the home Wi-Fi at once.
static char s_pinned_ssid[33];
static portMUX_TYPE s_pinned_lock = portMUX_INITIALIZER_UNLOCKED;
static void pinned_get(char *out)
{
    portENTER_CRITICAL(&s_pinned_lock);
    std::memcpy(out, s_pinned_ssid, sizeof(s_pinned_ssid));
    portEXIT_CRITICAL(&s_pinned_lock);
}
static void pinned_set(const uint8_t *ssid)
{
    portENTER_CRITICAL(&s_pinned_lock);
    std::memset(s_pinned_ssid, 0, sizeof(s_pinned_ssid));
    if (ssid) std::memcpy(s_pinned_ssid, ssid, sizeof(s_pinned_ssid) - 1);
    portEXIT_CRITICAL(&s_pinned_lock);
}

// The hotspot of an iPhone has only one access point: never look for a better one there
static bool on_phone_hotspot()
{
    esp_netif_ip_info_t ip = {};
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    return sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && (ntohl(ip.ip.addr) & 0xFFFFFFF0u) == 0xAC140A00u;
}

// While the box runs its own Wi-Fi for the setup: no scan, no reconnect
static std::atomic<bool> s_setup_hold{false};
extern "C" void box_wifi_setup_hold(bool on) { s_setup_hold.store(on); }

// For the settings: connect to a known network without asking for the password, "forget" also from the list
extern "C" bool box_wifi_known_password(const char *ssid, char *pwd_out, size_t n)
{
    cfg_net_t net;
    if (!cfg_net_find(ssid, &net)) {
        return false;
    }
    if (pwd_out && n) strlcpy(pwd_out, net.pwd, n);
    return true;
}
extern "C" void box_wifi_forget(const char *ssid) { cfg_net_forget(ssid); }

namespace brookesia::system_status {

namespace {

constexpr char TAG[] = "system_status";

constexpr uint16_t AXP2101_I2C_ADDRESS = 0x34;
constexpr uint8_t AXP2101_STATUS1_REG = 0x00;
constexpr uint8_t AXP2101_IC_TYPE_REG = 0x03;
constexpr uint8_t AXP2101_BATTERY_PERCENT_REG = 0xA4;
#ifndef BOX_READ_VBAT
#define BOX_READ_VBAT 1   // read battery voltage (0 = off)
#endif
constexpr uint8_t AXP2101_ADC_ENABLE_REG = 0x30;      // bit 0: measure the battery voltage
constexpr uint8_t AXP2101_VBAT_H_REG = 0x34;          // battery voltage in mV, 14 bits (H[5:0], L)
constexpr uint8_t AXP2101_CHIP_ID = 0x4A;

constexpr uint32_t AXP2101_I2C_SPEED_HZ = 400000;
constexpr int I2C_TIMEOUT_MS = 100;
constexpr uint32_t MONITOR_STOP_TIMEOUT_MS = 4000;
constexpr unsigned BATTERY_TRANSIENT_ERROR_LIMIT = 3;
constexpr unsigned PMU_RETRY_INTERVAL_CYCLES = 5;

constexpr char WIFI_NVS_NAMESPACE[] = "storage";
constexpr char WIFI_NVS_ENABLED_KEY[] = "wifi_en";

using StatusBar = esp_brookesia::systems::phone::StatusBar;

class SemaphoreLock {
public:
    explicit SemaphoreLock(SemaphoreHandle_t semaphore)
        : _semaphore(semaphore),
          _locked(semaphore != nullptr && xSemaphoreTake(semaphore, portMAX_DELAY) == pdTRUE)
    {
    }

    ~SemaphoreLock()
    {
        if (_locked) {
            xSemaphoreGive(_semaphore);
        }
    }

    bool isLocked() const
    {
        return _locked;
    }

    SemaphoreLock(const SemaphoreLock &) = delete;
    SemaphoreLock &operator=(const SemaphoreLock &) = delete;

private:
    SemaphoreHandle_t _semaphore;
    bool _locked;
};

class Monitor {
public:
    Monitor()
        : _api_mutex(xSemaphoreCreateMutex()),
          _wifi_mutex(xSemaphoreCreateMutex())
    {
    }

    esp_err_t start(StatusBar *status_bar, uint32_t refresh_period_ms)
    {
        if (status_bar == nullptr || refresh_period_ms < 100) {
            return ESP_ERR_INVALID_ARG;
        }

        if (_api_mutex == nullptr || _wifi_mutex == nullptr) {
            return ESP_ERR_NO_MEM;
        }
        SemaphoreLock api_lock(_api_mutex);
        if (!api_lock.isLocked()) {
            return ESP_FAIL;
        }

        if (_wifi_first.exchange(false)) {   // startWifiFirst() was here: only the battery and the icons are missing
            _refresh_period_ms = refresh_period_ms;
            _status_bar.store(status_bar);
            ESP_LOGI(TAG, "Wi-Fi is running since before the audio, now the battery, too");
            return ESP_OK;
        }
        if (_running.load() || _task.load() != nullptr) {
            return ESP_ERR_INVALID_STATE;
        }
        return launch(status_bar, refresh_period_ms);
    }

    // Woken in the dark: Wi-Fi on before audio and display start. The task then only looks for the network until start()
    // brings the status bar (the I2C bus for the battery does not exist yet either).
    esp_err_t startWifiFirst()
    {
        if (_api_mutex == nullptr || _wifi_mutex == nullptr) {
            return ESP_ERR_NO_MEM;
        }
        SemaphoreLock api_lock(_api_mutex);
        bool enabled = false;
        if (!api_lock.isLocked() || _running.load() || _task.load() != nullptr) {
            return ESP_ERR_INVALID_STATE;
        }
        if (loadWifiEnabled(enabled) != ESP_OK || !enabled) {
            return ESP_ERR_NOT_SUPPORTED;   // switched off: the normal way through start()
        }
        const esp_err_t result = launch(nullptr, 1000);
        _wifi_first.store(result == ESP_OK);
        return result;
    }

private:
    esp_err_t launch(StatusBar *status_bar, uint32_t refresh_period_ms)
    {
        esp_err_t result = ensureWifiStackInitialized();
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "Initialize Wi-Fi stack failed: %s", esp_err_to_name(result));
            return result;
        }

        bool wifi_enabled = false;
        result = loadWifiEnabled(wifi_enabled);
        if (result != ESP_OK) {
            ESP_LOGW(TAG, "Read persisted Wi-Fi state failed: %s", esp_err_to_name(result));
            wifi_enabled = false;
        }

        const esp_err_t pmu_result = status_bar ? tryInitializePmu() : ESP_OK;
        if (pmu_result != ESP_OK) {
            _last_pmu_init_error = pmu_result;
            _pmu_retry_countdown = PMU_RETRY_INTERVAL_CYCLES;
            ESP_LOGW(
                TAG,
                "AXP2101 unavailable; battery will remain unknown while Wi-Fi monitoring continues: %s",
                esp_err_to_name(pmu_result)
            );
        }

        result = esp_event_handler_instance_register(
            WIFI_EVENT, ESP_EVENT_ANY_ID, eventHandler, this, &_wifi_event_instance
        );
        if (result != ESP_OK) {
            cleanupDevice();
            return result;
        }

        result = esp_event_handler_instance_register(
            IP_EVENT, ESP_EVENT_ANY_ID, eventHandler, this, &_ip_event_instance
        );
        if (result != ESP_OK) {
            esp_event_handler_instance_unregister(
                WIFI_EVENT, ESP_EVENT_ANY_ID, _wifi_event_instance
            );
            _wifi_event_instance = nullptr;
            cleanupDevice();
            return result;
        }

        _status_bar = status_bar;
        _refresh_period_ms = refresh_period_ms;
        _wifi_enabled.store(wifi_enabled);
        _wifi_started.store(false);
        _wifi_event_connected.store(false);
        _wifi_reconnect_requested.store(false);
        _manual_wifi_configuration.store(false);
        _battery_error_streak = 0;
        _last_battery_error = ESP_OK;

        portENTER_CRITICAL(&_snapshot_lock);
        _snapshot = {};
        _snapshot.wifi_enabled = wifi_enabled;
        portEXIT_CRITICAL(&_snapshot_lock);

        _running.store(true);

        result = applyWifiEnabledState(wifi_enabled);
        if (result != ESP_OK) {
            ESP_LOGW(TAG, "Restore Wi-Fi state failed: %s", esp_err_to_name(result));
        }

        TaskHandle_t task = nullptr;
        // Kiste: 6 instead of 4 KB of stack (Wi-Fi scan, NVS list of known networks)
        if (xTaskCreate(taskEntry, "system_status", 6144, this, 3, &task) != pdPASS) {
            _running.store(false);
            if (wifi_enabled) {
                const esp_err_t rollback_result = applyWifiEnabledState(false);
                if (rollback_result != ESP_OK) {
                    ESP_LOGW(
                        TAG,
                        "Roll back Wi-Fi after task creation failure failed: %s",
                        esp_err_to_name(rollback_result)
                    );
                }
            }
            unregisterEventHandlers();
            cleanupDevice();
            _status_bar = nullptr;
            return ESP_ERR_NO_MEM;
        }
        _task.store(task);

        ESP_LOGI(
            TAG,
            "Monitoring AXP2101 battery and ESP-IDF Wi-Fi state (Wi-Fi %s)",
            wifi_enabled ? "enabled" : "disabled"
        );
        return ESP_OK;
    }

public:
    esp_err_t stop()
    {
        if (_api_mutex == nullptr) {
            return ESP_ERR_INVALID_STATE;
        }
        SemaphoreLock api_lock(_api_mutex);
        if (!api_lock.isLocked()) {
            return ESP_FAIL;
        }
        if (!_running.exchange(false)) {
            return ESP_ERR_INVALID_STATE;
        }

        // No new event callback can queue work after this point. The monitor
        // task is deliberately allowed to finish any bounded I2C transaction;
        // deleting it while the shared BSP bus is locked can corrupt the bus.
        unregisterEventHandlers();

        const TickType_t poll_delay = pdMS_TO_TICKS(10);
        const unsigned poll_count = MONITOR_STOP_TIMEOUT_MS / 10;
        for (unsigned i = 0; i < poll_count && _task.load() != nullptr; ++i) {
            vTaskDelay(poll_delay);
        }
        if (_task.load() != nullptr) {
            ESP_LOGE(TAG, "Monitor task did not stop safely within %" PRIu32 " ms", MONITOR_STOP_TIMEOUT_MS);
            return ESP_ERR_TIMEOUT;
        }

        cleanupDevice();
        _status_bar = nullptr;
        _wifi_event_connected.store(false);
        _wifi_reconnect_requested.store(false);
        return ESP_OK;
    }

    bool getSnapshot(Snapshot &snapshot)
    {
        portENTER_CRITICAL(&_snapshot_lock);
        snapshot = _snapshot;
        portEXIT_CRITICAL(&_snapshot_lock);
        // A connection event can arrive while the scan still owns the radio
        // and the monitor has not taken its next RSSI sample yet.
        snapshot.wifi_connected = snapshot.wifi_enabled && _wifi_event_connected.load();
        return _running.load();
    }

    esp_err_t setWifiEnabled(bool enabled)
    {
        SemaphoreLock api_lock(_api_mutex);
        if (!api_lock.isLocked()) {
            return ESP_ERR_INVALID_STATE;
        }
        if (!_running.load()) {
            return ESP_ERR_INVALID_STATE;
        }
        SemaphoreLock wifi_lock(_wifi_mutex);
        if (!wifi_lock.isLocked()) {
            return ESP_FAIL;
        }

        esp_err_t result = persistWifiEnabled(enabled);
        if (result != ESP_OK) {
            return result;
        }

        const bool was_enabled = _wifi_enabled.exchange(enabled);
        if (!enabled || !was_enabled) {
            _wifi_event_connected.store(false);
        }
        if (!enabled) {
            _wifi_reconnect_requested.store(false);
        }

        portENTER_CRITICAL(&_snapshot_lock);
        _snapshot.wifi_enabled = enabled;
        if (!enabled) {
            _snapshot.wifi_connected = false;
            _snapshot.wifi_rssi = -127;
        }
        portEXIT_CRITICAL(&_snapshot_lock);

        if (was_enabled == enabled && _wifi_started.load() == enabled) {
            return ESP_OK;
        }

        result = applyWifiEnabledState(enabled);
        return result;
    }

    esp_err_t scanWifi(wifi_ap_record_t *records, uint16_t &count)
    {
        uint16_t capacity = count;
        count = 0;
        if (records == nullptr || capacity == 0) {
            return ESP_ERR_INVALID_ARG;
        }

        // A join has priority over an explicit scan in ESP-IDF. Hold the
        // same lock as serviceWifiReconnect until the results are collected.
        // STA events update atomics without taking this lock.
        SemaphoreLock wifi_lock(_wifi_mutex);
        if (!wifi_lock.isLocked() || !_running.load() || !_wifi_enabled.load() ||
                !_wifi_started.load()) {
            return ESP_ERR_INVALID_STATE;
        }

        // Let a normal join finish first. If the driver is still busy, only
        // cancel an unassociated attempt. Never disconnect a working link.
        for (int i = 0; i < 32 && _wifi_connecting.load(); ++i) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        esp_err_t result = esp_wifi_scan_start(nullptr, true);
        if (result == ESP_ERR_WIFI_STATE) {
            wifi_ap_record_t current = {};
            if (!_wifi_event_connected.load() && esp_wifi_sta_get_ap_info(&current) != ESP_OK) {
                const esp_err_t cancel = esp_wifi_disconnect();
                if (cancel != ESP_OK && cancel != ESP_ERR_WIFI_NOT_CONNECT) {
                    return cancel;
                }
                _wifi_connecting.store(false);
                _wifi_reconnect_requested.store(true);
            }
            for (int i = 0; i < 3 && result == ESP_ERR_WIFI_STATE; ++i) {
                vTaskDelay(pdMS_TO_TICKS(100));
                result = esp_wifi_scan_start(nullptr, true);
            }
        }
        if (result != ESP_OK) {
            return result;
        }
        result = esp_wifi_scan_get_ap_records(&capacity, records);
        if (result == ESP_OK) {
            count = capacity;
        } else {
            esp_wifi_clear_ap_list();
        }
        return result;
    }

    esp_err_t connectWifi(const wifi_config_t &config)
    {
        SemaphoreLock api_lock(_api_mutex);
        if (!api_lock.isLocked()) {
            return ESP_ERR_INVALID_STATE;
        }
        if (!_running.load() || !_wifi_enabled.load()) {
            return ESP_ERR_INVALID_STATE;
        }
        SemaphoreLock wifi_lock(_wifi_mutex);
        if (!wifi_lock.isLocked()) {
            return ESP_FAIL;
        }

        _manual_wifi_configuration.store(true);
        _wifi_connecting.store(false);
        _wifi_event_connected.store(false);
        _wifi_reconnect_requested.store(false);

        const esp_err_t disconnect_result = esp_wifi_disconnect();
        if (disconnect_result != ESP_OK &&
                disconnect_result != ESP_ERR_WIFI_NOT_STARTED &&
                disconnect_result != ESP_ERR_WIFI_NOT_CONNECT) {
            ESP_LOGW(
                TAG, "Disconnect before applying STA configuration failed: %s",
                esp_err_to_name(disconnect_result)
            );
        }

        wifi_config_t mutable_config = config;
        // Kiste: scan all channels and take the strongest access point (repeaters in the house)
        mutable_config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        mutable_config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        // 802.11v: router/repeaters may send the box to a better access point (BTM).
        // Not 802.11k: they then ask again and again to measure all channels, even those in the 5 GHz band. While
        // the driver does that, the box hardly gets a packet out, a question once took two minutes.
        mutable_config.sta.rm_enabled = 0;
        mutable_config.sta.btm_enabled = 1;
        const esp_err_t result = esp_wifi_set_config(WIFI_IF_STA, &mutable_config);
        _manual_wifi_configuration.store(false);
        if (result != ESP_OK) {
            return result;
        }

        // home Wi-Fi chosen by hand = no special choice any more
        char ssid[33] = {};
        std::memcpy(ssid, config.sta.ssid, sizeof(config.sta.ssid));
        if (cfg_net_flags(ssid) & NET_HOME) {
            pinned_set(nullptr);
        } else {
            pinned_set(config.sta.ssid);
        }
        _wifi_retry_delay = 0;
        _user_pick.store(true);
        _wifi_reconnect_requested.store(true);
        return ESP_OK;
    }

    esp_err_t requestWifiConnect()
    {
        SemaphoreLock api_lock(_api_mutex);
        if (!api_lock.isLocked()) {
            return ESP_ERR_INVALID_STATE;
        }
        if (!_running.load() || !_wifi_enabled.load()) {
            return ESP_ERR_INVALID_STATE;
        }
        SemaphoreLock wifi_lock(_wifi_mutex);
        if (!wifi_lock.isLocked()) {
            return ESP_FAIL;
        }
        _wifi_retry_delay = 0;
        _wifi_reconnect_requested.store(true);
        return ESP_OK;
    }

private:
    static void taskEntry(void *arg)
    {
        static_cast<Monitor *>(arg)->taskLoop();
    }

    static void eventHandler(
        void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data
    )
    {
        (void)event_data;
        auto *monitor = static_cast<Monitor *>(arg);
        if (monitor == nullptr || !monitor->_running.load()) {
            return;
        }

        if (event_base == WIFI_EVENT) {
            switch (event_id) {
            case WIFI_EVENT_STA_START:
                monitor->_wifi_started.store(true);
                esp_wifi_set_ps(WIFI_PS_NONE);   // before connecting, see wifi_ps() in the voice engine
                monitor->setWifiPower(WIFI_POWER_NO_SIGNAL, 0);
                if (monitor->_wifi_enabled.load()) {
                    monitor->_wifi_reconnect_requested.store(true);
                }
                break;
            case WIFI_EVENT_STA_CONNECTED:
                monitor->_wifi_connecting.store(false);
                monitor->_wifi_event_connected.store(true);
                monitor->_wifi_reconnect_requested.store(false);
                break;
            case WIFI_EVENT_STA_DISCONNECTED: {
                // Kiste: log the reason, to understand why Wi-Fi drops
                const auto *info = static_cast<const wifi_event_sta_disconnected_t *>(event_data);
                if (info) {
                    ESP_LOGW(TAG, "Wi-Fi: disconnected: reason=%d rssi=%d bssid=%02x:%02x:%02x:%02x:%02x:%02x",
                             info->reason, info->rssi, info->bssid[0], info->bssid[1], info->bssid[2],
                             info->bssid[3], info->bssid[4], info->bssid[5]);
                }
                monitor->_wifi_connecting.store(false);
                monitor->_wifi_event_connected.store(false);
                if (monitor->_wifi_enabled.load() &&
                        !monitor->_manual_wifi_configuration.load()) {
                    monitor->_wifi_reconnect_requested.store(true);
                }
                break;
            }
            case WIFI_EVENT_STA_STOP:
                monitor->_wifi_connecting.store(false);
                monitor->_wifi_started.store(false);
                monitor->_wifi_event_connected.store(false);
                monitor->_wifi_reconnect_requested.store(false);
                break;
            default:
                break;
            }
        } else if (event_base == IP_EVENT) {
            if (event_id == IP_EVENT_STA_GOT_IP) {
                monitor->_remember_pending.store(true);   // Kiste: network into the list (in the monitor task)
                monitor->_wifi_event_connected.store(true);
                monitor->_wifi_reconnect_requested.store(false);
            } else if (event_id == IP_EVENT_STA_LOST_IP) {
                monitor->_wifi_event_connected.store(false);
            }
        }

    }

    void taskLoop()
    {
        while (_running.load()) {
            Snapshot next = {};
            next.battery_percent = -1;
            next.wifi_enabled = _wifi_enabled.load();
            next.wifi_rssi = -127;

            const bool all = _status_bar.load() != nullptr;   // false: started by startWifiFirst(), start() is still to come
            if (all && _pmu_device == nullptr) {
                if (_pmu_retry_countdown > 0) {
                    --_pmu_retry_countdown;
                } else {
                    const esp_err_t pmu_result = tryInitializePmu();
                    if (pmu_result != ESP_OK) {
                        _pmu_retry_countdown = PMU_RETRY_INTERVAL_CYCLES;
                        if (_last_pmu_init_error != pmu_result) {
                            ESP_LOGW(TAG, "AXP2101 retry failed: %s", esp_err_to_name(pmu_result));
                        }
                        _last_pmu_init_error = pmu_result;
                    } else {
                        _last_pmu_init_error = ESP_OK;
                        _battery_error_streak = 0;
                    }
                }
            }

            const esp_err_t battery_result = all ? readBattery(next) : ESP_OK;
            if (battery_result != ESP_OK) {
                ++_battery_error_streak;
                if (_last_battery_error != battery_result) {
                    ESP_LOGW(TAG, "Read AXP2101 failed: %s", esp_err_to_name(battery_result));
                    _last_battery_error = battery_result;
                }

                // Preserve every validity field with the last real sample for a
                // short I2C disturbance. Persistent failure becomes UNKNOWN and
                // causes the status bar to hide the battery instead of lying.
                portENTER_CRITICAL(&_snapshot_lock);
                if (_snapshot.battery_valid &&
                        _battery_error_streak <= BATTERY_TRANSIENT_ERROR_LIMIT) {
                    next.battery_valid = _snapshot.battery_valid;
                    next.battery_present = _snapshot.battery_present;
                    next.battery_percent = _snapshot.battery_percent;
                    next.battery_mv = _snapshot.battery_mv;
                    next.charging = _snapshot.charging;
                    next.battery_power_state = _snapshot.battery_power_state;
                    next.charger_status = _snapshot.charger_status;
                }
                portEXIT_CRITICAL(&_snapshot_lock);

                if (_pmu_device != nullptr &&
                        _battery_error_streak >= BATTERY_TRANSIENT_ERROR_LIMIT) {
                    cleanupDevice();
                    _pmu_retry_countdown = PMU_RETRY_INTERVAL_CYCLES;
                }
            } else {
                _battery_error_streak = 0;
                _last_battery_error = ESP_OK;
            }

            if (!_running.load()) {
                break;
            }

            {
                SemaphoreLock wifi_lock(_wifi_mutex);
                if (!wifi_lock.isLocked() || !_running.load()) {
                    break;
                }

                // Re-read the desired state while holding the same lock used
                // by the UI APIs. This prevents a stale monitor iteration from
                // overwriting a freshly toggled switch or new STA config.
                next.wifi_enabled = _wifi_enabled.load();
                if (next.wifi_enabled && !_wifi_started.load()) {
                    const esp_err_t wifi_start_result = applyWifiEnabledState(true);
                    if (wifi_start_result != ESP_OK && _last_wifi_start_error != wifi_start_result) {
                        ESP_LOGW(
                            TAG,
                            "Restore Wi-Fi enabled state failed: %s",
                            esp_err_to_name(wifi_start_result)
                        );
                    }
                    _last_wifi_start_error = wifi_start_result;
                } else if (!next.wifi_enabled && _wifi_started.load()) {
                    const esp_err_t wifi_stop_result = applyWifiEnabledState(false);
                    if (wifi_stop_result != ESP_OK && _last_wifi_start_error != wifi_stop_result) {
                        ESP_LOGW(
                            TAG,
                            "Retry Wi-Fi disabled state failed: %s",
                            esp_err_to_name(wifi_stop_result)
                        );
                    }
                    _last_wifi_start_error = wifi_stop_result;
                } else {
                    _last_wifi_start_error = ESP_OK;
                }

                serviceWifiReconnect();

                wifi_ap_record_t access_point = {};
                if (next.wifi_enabled && _wifi_event_connected.load() &&
                        esp_wifi_sta_get_ap_info(&access_point) == ESP_OK) {
                    next.wifi_connected = true;
                    next.wifi_rssi = access_point.rssi;
                    std::memcpy(next.wifi_ssid, access_point.ssid, sizeof(next.wifi_ssid) - 1);
                    setWifiPower(access_point.rssi, 0);
                    serviceRoam(access_point);
                } else if (next.wifi_enabled) {
                    next.wifi_connected = _wifi_event_connected.load();
                }

                portENTER_CRITICAL(&_snapshot_lock);
                _snapshot = next;
                portEXIT_CRITICAL(&_snapshot_lock);
            }

            updateStatusBar(next);
            if (_running.load()) {
                vTaskDelay(pdMS_TO_TICKS(_refresh_period_ms));
            }
        }

        cleanupDevice();
        _status_bar = nullptr;
        _task.store(nullptr);
        vTaskDelete(nullptr);
    }

    esp_err_t ensureWifiStackInitialized() const
    {
        esp_err_t result = esp_netif_init();
        if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
            return result;
        }

        result = esp_event_loop_create_default();
        if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
            return result;
        }

        if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") == nullptr &&
                esp_netif_create_default_wifi_sta() == nullptr) {
            return ESP_ERR_NO_MEM;
        }

        // Settings may already own the Wi-Fi driver. IDF 6.1 reports a
        // second esp_wifi_init as ESP_ERR_INVALID_STATE; reuse that driver.
        wifi_mode_t mode = WIFI_MODE_NULL;
        if (esp_wifi_get_mode(&mode) == ESP_OK) {
            return ESP_OK;
        }

        wifi_init_config_t wifi_config = WIFI_INIT_CONFIG_DEFAULT();
        result = esp_wifi_init(&wifi_config);
        if (result != ESP_OK && result != ESP_ERR_WIFI_INIT_STATE) {
            return result;
        }
        return ESP_OK;
    }

    esp_err_t readRegisters(uint8_t first_register, uint8_t *data, size_t size) const
    {
        if (_pmu_device == nullptr || data == nullptr || size == 0) {
            return ESP_ERR_INVALID_STATE;
        }
        return i2c_master_transmit_receive(
            _pmu_device, &first_register, sizeof(first_register), data, size, I2C_TIMEOUT_MS
        );
    }

    esp_err_t tryInitializePmu()
    {
        if (_pmu_device != nullptr) {
            return ESP_OK;
        }

        const i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
        if (bus == nullptr) {
            return ESP_ERR_INVALID_STATE;
        }

        const i2c_device_config_t device_config = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = AXP2101_I2C_ADDRESS,
            .scl_speed_hz = AXP2101_I2C_SPEED_HZ,
            .scl_wait_us = 0,
            .flags = {},
        };
        esp_err_t result = i2c_master_bus_add_device(bus, &device_config, &_pmu_device);
        if (result != ESP_OK) {
            _pmu_device = nullptr;
            return result;
        }

        uint8_t chip_id = 0;
        result = readRegisters(AXP2101_IC_TYPE_REG, &chip_id, sizeof(chip_id));
        if (result != ESP_OK || chip_id != AXP2101_CHIP_ID) {
            ESP_LOGW(
                TAG,
                "AXP2101 probe failed (result=%s, id=0x%02x)",
                esp_err_to_name(result),
                chip_id
            );
            cleanupDevice();
            return result == ESP_OK ? ESP_ERR_NOT_FOUND : result;
        }

        ESP_LOGI(TAG, "AXP2101 is online");
        return ESP_OK;
    }

    esp_err_t readBattery(Snapshot &snapshot) const
    {
        if (_pmu_device == nullptr) {
            return ESP_ERR_INVALID_STATE;
        }

        uint8_t status[2] = {};
        esp_err_t result = readRegisters(AXP2101_STATUS1_REG, status, sizeof(status));
        if (result != ESP_OK) {
            return result;
        }

        snapshot.battery_valid = true;
        snapshot.battery_present = (status[0] & (1U << 3)) != 0;
        snapshot.charger_status = status[1] & 0x07U;

        const uint8_t power_state = (status[1] >> 5) & 0x07U;
        switch (power_state) {
        case 0:
            snapshot.battery_power_state = BatteryPowerState::STANDBY;
            break;
        case 1:
            snapshot.battery_power_state = BatteryPowerState::CHARGING;
            break;
        case 2:
            snapshot.battery_power_state = BatteryPowerState::DISCHARGING;
            break;
        default:
            snapshot.battery_power_state = BatteryPowerState::UNKNOWN;
            break;
        }
        snapshot.charging = snapshot.battery_power_state == BatteryPowerState::CHARGING;

        if (!snapshot.battery_present) {
            snapshot.battery_percent = -1;
            return ESP_OK;
        }

        uint8_t percent = 0;
        result = readRegisters(AXP2101_BATTERY_PERCENT_REG, &percent, sizeof(percent));
        if (result != ESP_OK) {
            snapshot.battery_valid = false;
            return result;
        }
        if (percent > 100) {
            snapshot.battery_valid = false;
            return ESP_ERR_INVALID_RESPONSE;
        }

        snapshot.battery_percent = percent;

#if BOX_READ_VBAT
        // Battery voltage (to measure the consumption over time); switch on the ADC channel if needed
        uint8_t adc = 0;
        if (readRegisters(AXP2101_ADC_ENABLE_REG, &adc, 1) == ESP_OK && !(adc & 0x01U)) {
            const uint8_t w[2] = {AXP2101_ADC_ENABLE_REG, (uint8_t)(adc | 0x01U)};
            i2c_master_transmit(_pmu_device, w, sizeof(w), I2C_TIMEOUT_MS);
        }
        uint8_t vbat[2] = {};
        if (readRegisters(AXP2101_VBAT_H_REG, vbat, sizeof(vbat)) == ESP_OK) {
            snapshot.battery_mv = ((vbat[0] & 0x3FU) << 8) | vbat[1];
        }
#endif
        return ESP_OK;
    }

    esp_err_t loadWifiEnabled(bool &enabled) const
    {
        enabled = false;
        nvs_handle_t handle = 0;
        esp_err_t result = nvs_open(WIFI_NVS_NAMESPACE, NVS_READONLY, &handle);
        if (result == ESP_ERR_NVS_NOT_FOUND) {
            return ESP_OK;
        }
        if (result != ESP_OK) {
            return result;
        }

        int32_t value = 0;
        result = nvs_get_i32(handle, WIFI_NVS_ENABLED_KEY, &value);
        nvs_close(handle);
        if (result == ESP_ERR_NVS_NOT_FOUND) {
            return ESP_OK;
        }
        if (result != ESP_OK) {
            return result;
        }
        enabled = value != 0;
        return ESP_OK;
    }

    esp_err_t persistWifiEnabled(bool enabled) const
    {
        nvs_handle_t handle = 0;
        esp_err_t result = nvs_open(WIFI_NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (result != ESP_OK) {
            return result;
        }
        result = nvs_set_i32(handle, WIFI_NVS_ENABLED_KEY, enabled ? 1 : 0);
        if (result == ESP_OK) {
            result = nvs_commit(handle);
        }
        nvs_close(handle);
        return result;
    }

    esp_err_t applyWifiEnabledState(bool enabled)
    {
        _wifi_retry_delay = 0;
        _wifi_connecting.store(false);
        if (enabled) {
            if (!_wifi_started.load()) {
                esp_err_t result = esp_wifi_set_mode(WIFI_MODE_STA);
                if (result != ESP_OK) {
                    return result;
                }
                result = esp_wifi_start();
                if (result != ESP_OK) {
                    return result;
                }
                _wifi_started.store(true);
            }
            _wifi_reconnect_requested.store(true);
            return ESP_OK;
        }

        _wifi_reconnect_requested.store(false);
        _wifi_event_connected.store(false);
        (void)esp_wifi_scan_stop();
        (void)esp_wifi_disconnect();
        if (!_wifi_started.load()) {
            return ESP_OK;
        }

        const esp_err_t result = esp_wifi_stop();
        if (result == ESP_OK || result == ESP_ERR_WIFI_NOT_STARTED) {
            _wifi_started.store(false);
            return ESP_OK;
        }
        return result;
    }

public:
    void searchWifiNow() { _wifi_search_now.store(true); }

private:
    // Kiste: called every second while connected, too: the driver takes over limits from the access point and may change the value
    void setWifiPower(int rssi, int failed)
    {
        const bool low = wifi_power_low(_power_low.load(), rssi, failed);
        _power_low.store(low);
        const int want = low ? cfg_tune(TUNE_wifi_power) : WIFI_POWER_FULL;
        int8_t now = 0;
        if (want == _power_want.load() && esp_wifi_get_max_tx_power(&now) == ESP_OK && now == _power_is.load()) return;
        const esp_err_t result = esp_wifi_set_max_tx_power(static_cast<int8_t>(want * 4));   // steps of 0.25 dBm
        esp_wifi_get_max_tx_power(&now);   // the driver knows only some values and rounds down
        _power_is.store(now);
        if (_power_want.exchange(want) != want || result != ESP_OK) {
            ESP_LOGI(TAG, "Wi-Fi: transmitting with %d dBm (signal %d, failed %d): %s", now / 4, rssi, failed, esp_err_to_name(result));
        }
    }

    void serviceWifiReconnect()
    {
        if (_remember_pending.exchange(false)) {
            _quick_connect = true;   // that worked, the next connection may take the short way again
            rememberCurrent();
        }
        if (_wifi_event_connected.load()) {
            _wifi_retry_delay = 0;
            _wifi_searching = false;
            _wifi_search_now.store(false);
            _wifi_failed = 0;
            return;
        }
        if (s_setup_hold.load()) {
            return;   // own Wi-Fi for the setup: every scan would throw the phone out
        }
        const TickType_t now = xTaskGetTickCount();
        if (!_wifi_searching) {
            _wifi_searching = true;
            _wifi_search_since = now;
        }
        // Somebody switches the display on or talks, maybe back home: look at once, then go on with the shortest slow pause
        const bool lit = box_power_screen() != BOX_SCREEN_OFF;
        if (_wifi_search_now.exchange(false) || (lit && !_wifi_lit)) {
            _wifi_retry_delay = 0;
            _wifi_search_since = now - pdMS_TO_TICKS(1000 * wifi_retry_used(pdTICKS_TO_MS(now - _wifi_search_since) / 1000));
        }
        _wifi_lit = lit;
        if (!_wifi_enabled.load() || !_wifi_started.load() ||
                _manual_wifi_configuration.load() || _wifi_connecting.load() ||
                now - _wifi_last_attempt < _wifi_retry_delay ||
                !_wifi_reconnect_requested.exchange(false)) {
            return;
        }

        // Keep looking for a saved network when it comes back, leaving
        // progressively longer windows for the user to select another one.
        _wifi_last_attempt = now;
        Snapshot power = {};
        const bool on_battery = getSnapshot(power) && power.battery_power_state == BatteryPowerState::DISCHARGING;
        _wifi_retry_delay = pdMS_TO_TICKS(wifi_retry_ms(pdTICKS_TO_MS(_wifi_retry_delay),
                                                        pdTICKS_TO_MS(now - _wifi_search_since) / 1000, on_battery));
        _wifi_connecting.store(true);
        const int failed = _wifi_failed++;   // until it works
        // Kiste: set the saved configuration to "scan all channels, take the strongest access point"
        // (repeaters in the house); otherwise the ESP takes the first one it finds.
        // Just chosen in the settings: do not overrule this attempt
        if (!_user_pick.exchange(false) && connectBestKnown(failed)) {
            return;
        }
        wifi_config_t saved = {};
        if (esp_wifi_get_config(WIFI_IF_STA, &saved) == ESP_OK && saved.sta.ssid[0] &&
                (saved.sta.scan_method != WIFI_ALL_CHANNEL_SCAN || saved.sta.sort_method != WIFI_CONNECT_AP_BY_SIGNAL ||
                 saved.sta.rm_enabled || !saved.sta.btm_enabled || saved.sta.bssid_set || saved.sta.channel)) {
            saved.sta.channel = 0;
            saved.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
            saved.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
            saved.sta.rm_enabled = 0;
            saved.sta.btm_enabled = 1;
            saved.sta.bssid_set = false;
            esp_wifi_set_config(WIFI_IF_STA, &saved);
        }
        setWifiPower(WIFI_POWER_NO_SIGNAL, failed);
        const esp_err_t result = esp_wifi_connect();
        if (result == ESP_OK) {
            _last_wifi_connect_error = ESP_OK;
            return;
        }

        _wifi_connecting.store(false);
        if (result == ESP_ERR_WIFI_SSID) {
            // A new board or a forgotten network has nothing to reconnect to. But networks from the setup page are only in our
            // own list: keep looking until one of them is in sight, the router may still be starting after a power cut.
            static cfg_net_t any;
            if (cfg_net_list(&any, 1) > 0) _wifi_reconnect_requested.store(true);
            return;
        }
        if (_last_wifi_connect_error != result) {
            ESP_LOGW(TAG, "Wi-Fi reconnect request failed: %s", esp_err_to_name(result));
            _last_wifi_connect_error = result;
        }
        _wifi_reconnect_requested.store(true);
    }

    // Kiste: current network (with password) into the list of known networks
    void rememberCurrent()
    {
        wifi_config_t cur = {};
        if (esp_wifi_get_config(WIFI_IF_STA, &cur) != ESP_OK || cur.sta.ssid[0] == 0) {
            return;
        }
        char ssid[33] = {};
        std::memcpy(ssid, cur.sta.ssid, sizeof(cur.sta.ssid));
        char pwd[65] = {};
        std::memcpy(pwd, cur.sta.password, sizeof(cur.sta.password));
        cfg_net_used(ssid, pwd);
    }

    // Kiste: own roaming when the signal is weak. Router/repeaters can also send the box on with
    // 802.11v, but do not do so reliably. If the smoothed signal is below
    // roam_below, the box looks for its network once; if another access point is at least
    // roam_gain stronger (box_tune.h), it disconnects and serviceWifiReconnect takes the strongest (2-4 s pause).
    // No regular scans when the signal is good: they made downloads stall.
    static constexpr int ROAM_WEAK_DBM = -80;   // below this, scan more often
    void serviceRoam(const wifi_ap_record_t &ap)
    {
        if (_manual_wifi_configuration.load() || s_setup_hold.load() || on_phone_hotspot()) {
            return;
        }
        if (box_ota_busy()) {   // an update cannot go on loading after a disconnect
            return;
        }
        if (std::memcmp(ap.bssid, _roam_bssid, sizeof(_roam_bssid)) != 0) {   // new access point
            std::memcpy(_roam_bssid, ap.bssid, sizeof(_roam_bssid));
            _roam_ema4 = ap.rssi * 4;
            ESP_LOGI(TAG, "Wi-Fi: connected to %02x:%02x:%02x:%02x:%02x:%02x channel %d, %d dBm", ap.bssid[0],
                     ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5], ap.primary, ap.rssi);
            _roam_last = xTaskGetTickCount();   // let it settle first
            _roam_cooldown = pdMS_TO_TICKS(10000);
            // While connecting, a much stronger access point was in sight, but the driver has fallen back to a
            // weaker one (seen when the nearest one did not answer on wake-up and the box ended up with
            // -80 dBm): scan again after 3 s instead of 10 s.
            if (_connect_best_rssi > -127 && ap.rssi + cfg_tune(TUNE_roam_gain) <= _connect_best_rssi &&
                    std::memcmp(ap.bssid, _connect_best_bssid, sizeof(_connect_best_bssid)) != 0) {
                ESP_LOGW(TAG, "Wi-Fi: weaker than expected (best one in the scan %d dBm), scanning again soon",
                         _connect_best_rssi);
                _roam_cooldown = pdMS_TO_TICKS(3000);
            }
            _connect_best_rssi = -127;
            return;
        }
        _roam_ema4 += ap.rssi - _roam_ema4 / 4;   // moving average over ~4 s (values x4)
        const int rssi = _roam_ema4 / 4;
        const TickType_t now = xTaskGetTickCount();
        if (rssi >= cfg_tune(TUNE_roam_below) || now - _roam_last < _roam_cooldown) {
            return;
        }
        _roam_last = now;
        _roam_cooldown = pdMS_TO_TICKS(rssi < ROAM_WEAK_DBM ? 15000 : 30000);

        // Scan without SSID filter and filter here: with several repeaters the filtered scan returned
        // nothing twice although one was there with -47 dBm. The unfiltered scan while connecting
        // (connectBestKnown) finds it reliably.
        wifi_scan_config_t scan = {};
        scan.show_hidden = false;
        scan.scan_type = WIFI_SCAN_TYPE_ACTIVE;
        scan.scan_time.active.min = 40;
        scan.scan_time.active.max = 120;   // ~1.5 s for all 13 channels
        const esp_err_t scan_err = esp_wifi_scan_start(&scan, true);
        uint16_t total = 0;
        static wifi_ap_record_t recs[20];   // only this task, not on the 6 KB stack
        uint16_t count = 0;
        if (scan_err == ESP_OK) {
            esp_wifi_scan_get_ap_num(&total);
            count = std::min<uint16_t>(total, 20);
            if (esp_wifi_scan_get_ap_records(&count, recs) != ESP_OK) {   // frees the driver's list, too
                count = 0;
            }
        }
        const wifi_ap_record_t *best = nullptr;
        int same_ssid = 0;
        for (uint16_t i = 0; i < count; ++i) {   // sorted by signal
            if (std::strncmp(reinterpret_cast<const char *>(recs[i].ssid), reinterpret_cast<const char *>(ap.ssid),
                             sizeof(ap.ssid)) != 0) {
                continue;
            }
            ++same_ssid;
            if (best == nullptr && std::memcmp(recs[i].bssid, ap.bssid, sizeof(ap.bssid)) != 0) {
                best = &recs[i];
            }
        }
        if (scan_err != ESP_OK || same_ssid == 0) {
            ESP_LOGW(TAG, "roaming: %d dBm, scan without a result (%s, %u networks)", rssi, esp_err_to_name(scan_err),
                     total);
            if (rssi < ROAM_WEAK_DBM) {   // very weak: connect again, the scan for that finds the strongest
                ESP_LOGW(TAG, "roaming: very weak, connecting again");
                _wifi_retry_delay = 0;
                esp_wifi_disconnect();
            }
            return;
        }
        if (best == nullptr || best->rssi < rssi + cfg_tune(TUNE_roam_gain)) {
            ESP_LOGI(TAG, "roaming: %d dBm, no access point that is clearly better (best other %d dBm)", rssi,
                     best ? best->rssi : -127);
            return;
        }
        ESP_LOGW(TAG, "roaming: %d dBm -> %02x:%02x:%02x:%02x:%02x:%02x channel %d with %d dBm, changing", rssi,
                 best->bssid[0], best->bssid[1], best->bssid[2], best->bssid[3], best->bssid[4], best->bssid[5],
                 best->primary, best->rssi);
        _wifi_retry_delay = 0;   // connect again soon
        esp_wifi_disconnect();   // STA_DISCONNECTED -> serviceWifiReconnect takes the strongest
    }

    // Kiste: take the best known network in sight: home Wi-Fi if there, otherwise the
    // strongest known one. Only set in RAM, the saved Wi-Fi stays.
    // false = no known network in sight, then try the saved one as before.
    bool connectBestKnown(int failed)
    {
        wifi_scan_config_t scan = {};
        scan.show_hidden = false;
        if (esp_wifi_scan_start(&scan, true) != ESP_OK) {
            return false;
        }
        uint16_t count = 0;
        esp_wifi_scan_get_ap_num(&count);
        count = std::min<uint16_t>(count, 30);
        // Not on the stack (the task had only 4 KB, 30 entries would be ~2.7 KB): that once gave a
        // crash loop. Static is fine, only this task calls it.
        static wifi_ap_record_t recs[30];
        if (esp_wifi_scan_get_ap_records(&count, recs) != ESP_OK) {
            return false;
        }
        static cfg_net_t net;
        char pinned[33];
        pinned_get(pinned);
        const wifi_ap_record_t *best = nullptr;
        int best_rank = -1;   // 2 = chosen by hand, 1 = home Wi-Fi, 0 = known otherwise
        for (uint16_t i = 0; i < count; ++i) {   // the list is sorted by signal, strongest first
            const char *ssid = reinterpret_cast<const char *>(recs[i].ssid);
            if (!ssid[0] || !cfg_net_find(ssid, &net)) {
                continue;
            }
            const bool home = net.flags & NET_HOME;
            const int rank = (pinned[0] && std::strncmp(ssid, pinned, sizeof(recs[i].ssid)) == 0) ? 2 : home ? 1 : 0;
            if (rank > best_rank) {   // same rank: the first (stronger) one stays
                best = &recs[i];
                best_rank = rank;
            }
        }
        if (best == nullptr) {
            return false;
        }
        const char *ssid = reinterpret_cast<const char *>(best->ssid);
        if (!cfg_net_find(ssid, &net)) {
            return false;
        }
        wifi_config_t cfg = {};
        std::memcpy(cfg.sta.ssid, best->ssid, sizeof(cfg.sta.ssid));
        std::memcpy(cfg.sta.password, net.pwd, sizeof(cfg.sta.password));   // 64 characters without an end are allowed
        cfg.sta.threshold.authmode = net.pwd[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        cfg.sta.pmf_cfg.capable = true;
        cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        cfg.sta.btm_enabled = 1;
        // The scan above has just found the strongest access point: go straight there. Otherwise the driver looks through
        // all channels once more, 2.4 s in which a question waits. Only the channel is not enough, with the scan of all
        // channels it is just the first one. If that access point does not answer, the next attempt lets the driver
        // choose again, it then takes another one, too.
        const bool quick = std::exchange(_quick_connect, false) && best->primary;
        if (quick) {
            cfg.sta.scan_method = WIFI_FAST_SCAN;
            cfg.sta.channel = best->primary;
            cfg.sta.bssid_set = true;
            std::memcpy(cfg.sta.bssid, best->bssid, sizeof(cfg.sta.bssid));
        }
        ESP_LOGI(TAG, "connecting to known Wi-Fi \"%s\" (%d dBm, %02x:%02x:%02x:%02x:%02x:%02x channel %d%s)", ssid,
                 best->rssi, best->bssid[0], best->bssid[1], best->bssid[2], best->bssid[3], best->bssid[4],
                 best->bssid[5], best->primary, quick ? ", directly" : "");
        _connect_best_rssi = best->rssi;   // serviceRoam compares it with where the driver really ends up
        std::memcpy(_connect_best_bssid, best->bssid, sizeof(_connect_best_bssid));
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        esp_wifi_set_config(WIFI_IF_STA, &cfg);
        esp_wifi_set_storage(WIFI_STORAGE_FLASH);
        setWifiPower(best->rssi, failed);
        const esp_err_t result = esp_wifi_connect();
        if (result != ESP_OK) {
            _wifi_connecting.store(false);
            _wifi_reconnect_requested.store(true);
        }
        return true;
    }

    void updateStatusBar(const Snapshot &snapshot) const
    {
        StatusBar *const bar = _status_bar.load();
        if (bar == nullptr || !_running.load()) {
            return;
        }

        // This monitor task does not own the LVGL lock (or the Wi-Fi mutex) on
        // entry.  Wait until the LVGL worker completes its current frame rather
        // than emitting a timeout every refresh cycle during an expensive draw.
        // stop() is not called from an LVGL callback in this firmware.
        auto &gui_lock = esp_brookesia::gui::LvLock::getInstance();
        if (!gui_lock.lock(-1)) {
            return;
        }
        if (!_running.load()) {
            gui_lock.unlock();
            return;
        }

        if (!snapshot.battery_valid || !snapshot.battery_present) {
            bar->hideBatteryIcon();
            bar->hideBatteryPercent();
        } else {
            bar->setBatteryPercent(snapshot.charging, snapshot.battery_percent);
            bar->showBatteryIcon();
            bar->showBatteryPercent();
        }

        StatusBar::WifiState wifi_state = StatusBar::WifiState::DISCONNECTED;
        if (snapshot.wifi_connected) {
            if (snapshot.wifi_rssi >= -55) {
                wifi_state = StatusBar::WifiState::SIGNAL_3;
            } else if (snapshot.wifi_rssi >= -70) {
                wifi_state = StatusBar::WifiState::SIGNAL_2;
            } else {
                wifi_state = StatusBar::WifiState::SIGNAL_1;
            }
        }
        bar->setWifiIconState(wifi_state);
        gui_lock.unlock();
    }

    void unregisterEventHandlers()
    {
        if (_wifi_event_instance != nullptr) {
            esp_event_handler_instance_unregister(
                WIFI_EVENT, ESP_EVENT_ANY_ID, _wifi_event_instance
            );
            _wifi_event_instance = nullptr;
        }
        if (_ip_event_instance != nullptr) {
            esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, _ip_event_instance);
            _ip_event_instance = nullptr;
        }
    }

    void cleanupDevice()
    {
        if (_pmu_device != nullptr) {
            i2c_master_bus_rm_device(_pmu_device);
            _pmu_device = nullptr;
        }
    }

    std::atomic<StatusBar *> _status_bar = nullptr;
    std::atomic<bool> _wifi_first = false;         // Kiste: startWifiFirst() has run, start() not yet
    i2c_master_dev_handle_t _pmu_device = nullptr;
    esp_event_handler_instance_t _wifi_event_instance = nullptr;
    esp_event_handler_instance_t _ip_event_instance = nullptr;
    SemaphoreHandle_t _api_mutex = nullptr;
    SemaphoreHandle_t _wifi_mutex = nullptr;
    std::atomic<TaskHandle_t> _task = nullptr;
    std::atomic<bool> _running = false;
    std::atomic<bool> _wifi_enabled = false;
    std::atomic<bool> _wifi_started = false;
    std::atomic<bool> _wifi_event_connected = false;
    std::atomic<bool> _wifi_reconnect_requested = false;
    uint8_t _roam_bssid[6] = {};
    int _roam_ema4 = 0;
    TickType_t _roam_last = 0;
    TickType_t _roam_cooldown = 0;
    std::atomic<bool> _power_low = true;   // setWifiPower(), from the event task and the monitor task
    std::atomic<int> _power_want = 0;
    std::atomic<int8_t> _power_is = 0;
    int _wifi_failed = 0;         // only the monitor task: connections in a row that did not work
    bool _quick_connect = true;   // only the monitor task: straight to the access point found, once per connection
    int _connect_best_rssi = -127;
    uint8_t _connect_best_bssid[6] = {};
    std::atomic<bool> _wifi_connecting = false;
    TickType_t _wifi_last_attempt = 0;
    TickType_t _wifi_retry_delay = 0;
    TickType_t _wifi_search_since = 0;             // Kiste: see wifi_retry.h
    bool _wifi_searching = false;
    bool _wifi_lit = false;
    std::atomic<bool> _wifi_search_now = false;
    std::atomic<bool> _remember_pending = false;   // Kiste: network into the list after GOT_IP
    std::atomic<bool> _user_pick = false;          // Kiste: network just chosen in the settings
    std::atomic<bool> _manual_wifi_configuration = false;
    uint32_t _refresh_period_ms = 1000;
    esp_err_t _last_battery_error = ESP_OK;
    esp_err_t _last_pmu_init_error = ESP_OK;
    esp_err_t _last_wifi_start_error = ESP_OK;
    esp_err_t _last_wifi_connect_error = ESP_OK;
    unsigned _battery_error_streak = 0;
    unsigned _pmu_retry_countdown = 0;

    portMUX_TYPE _snapshot_lock = portMUX_INITIALIZER_UNLOCKED;
    Snapshot _snapshot = {};
};

Monitor &monitor()
{
    static Monitor instance;
    return instance;
}

} // namespace

esp_err_t start(StatusBar *status_bar, uint32_t refresh_period_ms)
{
    return monitor().start(status_bar, refresh_period_ms);
}

esp_err_t stop()
{
    return monitor().stop();
}

esp_err_t start_wifi_first()
{
    return monitor().startWifiFirst();
}

bool get_snapshot(Snapshot &snapshot)
{
    return monitor().getSnapshot(snapshot);
}

esp_err_t set_wifi_enabled(bool enabled)
{
    return monitor().setWifiEnabled(enabled);
}

esp_err_t scan_wifi(wifi_ap_record_t *records, uint16_t &count)
{
    return monitor().scanWifi(records, count);
}

esp_err_t connect_wifi(const wifi_config_t &config)
{
    return monitor().connectWifi(config);
}

esp_err_t request_wifi_connect()
{
    return monitor().requestWifiConnect();
}

} // namespace brookesia::system_status

// Access from C for the components of the box (voice_engine.c)
extern "C" bool box_battery_get(int *percent, int *mv, bool *charging)
{
    brookesia::system_status::Snapshot snap;
    if (!brookesia::system_status::get_snapshot(snap) || !snap.battery_valid) {
        return false;
    }
    if (percent) *percent = snap.battery_percent;
    if (mv) *mv = snap.battery_mv;
    if (charging) *charging = snap.charging;
    return true;
}

// For the setup (box_setup.c): switch Wi-Fi on and get the names nearby, each only once
extern "C" int box_wifi_scan_names(char (*out)[33], int max)
{
    using namespace brookesia::system_status;
    (void)set_wifi_enabled(true);
    static wifi_ap_record_t recs[30];   // only the setup task calls this
    uint16_t count = 30;
    if (scan_wifi(recs, count) != ESP_OK) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < count && n < max; ++i) {
        char ssid[33] = {};
        std::memcpy(ssid, recs[i].ssid, 32);
        bool have = ssid[0] == 0;
        for (int k = 0; k < n && !have; ++k) {
            have = std::strcmp(out[k], ssid) == 0;
        }
        if (!have) std::memcpy(out[n++], ssid, 33);
    }
    return n;
}
extern "C" void box_wifi_search_now(void) { brookesia::system_status::monitor().searchWifiNow(); }
extern "C" void box_wifi_reconnect(void) { (void)brookesia::system_status::request_wifi_connect(); }
