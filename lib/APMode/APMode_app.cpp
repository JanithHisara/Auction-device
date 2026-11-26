#include "APMode_app.h"
#include "APMode_driver.h"
#include "APMode_hal.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// ─── Task handle ──────────────────────────────────────────────────────────────
TaskHandle_t APModeAppHandle = NULL;
static volatile bool s_stopRequested = false;

// ─── FreeRTOS task ────────────────────────────────────────────────────────────
void APMode_app(void* pvParameters)
{
    Serial.println("[APMODE_TASK] AP Mode task started.");
    Serial.flush();

    bool started = APMode_start();
    if (started)
    {
        Serial.printf("[APMODE_TASK] AP active — SSID: %s  IP: %s\n",
                      AP_SSID, APMode_getAPIP());
    }
    else
    {
        Serial.println("[APMODE_TASK] APMode_start() failed — task will idle.");
    }
    Serial.flush();

    while (!s_stopRequested)
    {
        if (started) APMode_handle();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    APMode_stop(); // Clean up in the task that owns the server and DNS objects.
    APModeAppHandle = NULL;
    vTaskDelete(NULL);
}

// ─── Public API ───────────────────────────────────────────────────────────────
bool APMode_app_start()
{
    if (APModeAppHandle != NULL)
    {
        Serial.println("[APMODE_TASK] Task already running — ignoring start request.");
        return true;
    }

    s_stopRequested = false;
    BaseType_t result = xTaskCreatePinnedToCore(
        APMode_app,          // task function
        "APMode_app",        // task name
        4096,                // stack size (words)
        NULL,                // parameters
        1,                   // priority
        &APModeAppHandle,    // task handle
        0                    // core 0
    );

    if (result != pdPASS)
    {
        Serial.println("[APMODE_TASK] Failed to create FreeRTOS task.");
        APModeAppHandle = NULL;
        return false;
    }

    Serial.println("[APMODE_TASK] FreeRTOS task created on Core 0.");
    return true;
}

void APMode_app_stop()
{
    if (APModeAppHandle != NULL) {
        s_stopRequested = true; // Deferred shutdown avoids cross-core server races.
    }
}

bool APMode_app_isRunning()
{
    return APModeAppHandle != NULL;
}

bool APMode_app_hasSavedConfig()
{
    return APMode_hasSavedConfig();
}

void APMode_app_loadCredentials(char* ssid, char* pass, char* deviceId, size_t len)
{
    APMode_loadSavedSSID(ssid,     len);
    APMode_loadSavedPass(pass,     len);
    APMode_loadDeviceId (deviceId, len);
}
