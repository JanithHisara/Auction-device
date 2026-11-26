#include <atomic>
#include <stdint.h>

namespace {
// RTC time can survive a watchdog reset. A plausible date alone is not proof
// that the clock is current enough to verify a recently renewed certificate.
static std::atomic<bool> s_timeSynchronized(false);
static std::atomic<bool> s_timeSyncRequested(false);
static std::atomic<bool> s_timeSyncLogged(false);
constexpr int64_t MIN_NETWORK_TIME = 1700000000;

bool acceptNetworkTime(int64_t epoch) {
    bool valid = epoch >= MIN_NETWORK_TIME;
    s_timeSynchronized = valid;
    s_timeSyncLogged = false;
    return valid;
}

bool networkTimeReady(int64_t epoch) {
    return s_timeSynchronized && epoch >= MIN_NETWORK_TIME;
}

void requestNetworkTimeSync() {
    s_timeSynchronized = false;
    s_timeSyncRequested = true;
}

bool timeSyncRetryDue(bool started, bool ready, uint32_t now, uint32_t lastAttempt) {
    return !started || (!ready && static_cast<uint32_t>(now - lastAttempt) >= 30000);
}
} // namespace

#if !defined(WIFI_APP_NATIVE_TEST)
#include "WiFi_app.h"
#include "APMode_app.h"
#include "APMode_hal.h"
#include <time.h>
#include <esp_sntp.h>

// =========================================================================
// FreeRTOS Wi-Fi Connection Manager & SNTP Time Synchronization Task
// =========================================================================

TaskHandle_t WiFiAppHandle = NULL;
static bool isWiFiConnectedFlag = false;

bool WiFi_app_isTimeSynchronized() {
    return networkTimeReady(time(nullptr));
}

void WiFi_app_requestTimeSync() {
    requestNetworkTimeSync();
    if (WiFiAppHandle) xTaskNotifyGive(WiFiAppHandle);
}

void WiFi_app(void *pvParameters)
{
    Serial.println("[WIFI_TASK] FreeRTOS Wi-Fi manager started.");
    Serial.flush();

    char ssidBuf[64] = {0};
    char passBuf[64] = {0};
    // The credential loader uses the same capacity for all three buffers.
    char devIdBuf[64] = {0};

    // Load credentials from flash if saved, else fallback to defaults
    if (APMode_app_hasSavedConfig())
    {
        APMode_app_loadCredentials(ssidBuf, passBuf, devIdBuf, sizeof(ssidBuf));
        Serial.printf("[WIFI_TASK] Using saved credentials for SSID: '%s'\n", ssidBuf);
    }
    else
    {
        Serial.printf("[WIFI_TASK] No saved credentials found. Using default SSID: '%s'\n", DEFAULT_WIFI_SSID);
        strncpy(ssidBuf, DEFAULT_WIFI_SSID, sizeof(ssidBuf) - 1);
        strncpy(passBuf, DEFAULT_WIFI_PASS, sizeof(passBuf) - 1);
    }

    // Initial connection attempt
    isWiFiConnectedFlag = WiFi_init(ssidBuf, passBuf);
    bool timeStarted = false;
    uint32_t lastTimeAttempt = 0;
    const char* timeServers[] = { "pool.ntp.org", "time.google.com", "time.cloudflare.com" };
    unsigned nextTimeServer = 0;
    sntp_set_time_sync_notification_cb([](struct timeval* value) {
        if (value && acceptNetworkTime(value->tv_sec) && WiFiAppHandle)
            xTaskNotifyGive(WiFiAppHandle);
    });

    while (1)
    {
        // If AP mode task is running, don't interrupt with aggressive reconnection loops
        if (APMode_app_isRunning())
        {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        // Only this task starts/restarts SNTP. A request remains pending while
        // offline, and an unanswered request is retried without blocking the UI.
        if (WiFi_isConnected()) {
            bool requested = s_timeSyncRequested.exchange(false);
            if (requested || timeSyncRetryDue(timeStarted, WiFi_app_isTimeSynchronized(), millis(), lastTimeAttempt)) {
                Serial.println("[TIME] Synchronizing network time before secure connection...");
                configTime(19800, 0, timeServers[nextTimeServer], timeServers[(nextTimeServer + 1) % 3],
                           timeServers[(nextTimeServer + 2) % 3]);
                nextTimeServer = (nextTimeServer + 1) % 3;
                timeStarted = true;
                lastTimeAttempt = millis();
            }
            if (WiFi_app_isTimeSynchronized() && !s_timeSyncLogged.exchange(true)) {
                time_t now = time(nullptr);
                struct tm utc;
                char timestamp[32];
                gmtime_r(&now, &utc);
                strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S UTC", &utc);
                Serial.printf("[TIME] Network clock synchronized: %s\n", timestamp);
            }
        }

        bool currentStatus = WiFi_isConnected();

        if (currentStatus != isWiFiConnectedFlag)
        {
            isWiFiConnectedFlag = currentStatus;
            if (isWiFiConnectedFlag)
            {
                Serial.printf("[WIFI_TASK] Wi-Fi Link Restored! IP: %s\n", WiFi_getIP().c_str());
            }
            else
            {
                Serial.println("[WIFI_TASK] Wi-Fi Connection Lost! Attempting auto-reconnect...");
            }
            Serial.flush();
        }

        // Auto-reconnect if disconnected
        if (!isWiFiConnectedFlag)
        {
            if (APMode_app_hasSavedConfig())
            {
                APMode_app_loadCredentials(ssidBuf, passBuf, devIdBuf, sizeof(ssidBuf));
            }
            isWiFiConnectedFlag = WiFi_init(ssidBuf, passBuf);
        }

        // Virtual delay for checking connection state
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(WIFI_CHECK_INTERVAL_MS));
    }
}

#endif // !defined(WIFI_APP_NATIVE_TEST)

