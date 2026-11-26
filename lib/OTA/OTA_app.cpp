#include "OTA_app.h"
#include "APMode_app.h"
#include "WiFi_driver.h"

// =========================================================================
// On-Demand GitHub OTA Task (Runs Only When ota_pending == 1 at Boot)
// =========================================================================

TaskHandle_t OTAAppHandle = NULL;

static portMUX_TYPE s_otaMux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_otaActive = false;
static OTAProgress s_progress = { OTAState::Idle, 0, "", "" };

static void updateProgress(const OTAProgress& p)
{
    portENTER_CRITICAL(&s_otaMux);
    s_progress = p;
    portEXIT_CRITICAL(&s_otaMux);
}

bool OTA_app_init()
{
    bool pending = OTA_isPending();
    portENTER_CRITICAL(&s_otaMux);
    s_otaActive = pending;
    if (pending)
    {
        s_progress.state = OTAState::Checking;
        s_progress.percent = 0;
        strlcpy(s_progress.statusText, "Waiting for Wi-Fi...", sizeof(s_progress.statusText));
        char curVer[32] = {0};
        OTA_getCurrentVersion(curVer, sizeof(curVer));
        snprintf(s_progress.detailText, sizeof(s_progress.detailText), "Current: v%s", curVer);
    }
    else
    {
        memset(&s_progress, 0, sizeof(s_progress));
        s_progress.state = OTAState::Idle;
    }
    portEXIT_CRITICAL(&s_otaMux);

    Serial.printf("[OTA_TASK] Boot ota_pending flag = %d\n", pending ? 1 : 0);
    return pending;
}

bool OTA_app_isActive()
{
    portENTER_CRITICAL(&s_otaMux);
    bool active = s_otaActive;
    portEXIT_CRITICAL(&s_otaMux);
    return active;
}

void OTA_app_getProgress(OTAProgress* out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_otaMux);
    *out = s_progress;
    portEXIT_CRITICAL(&s_otaMux);
}

void OTA_app_requestAndReboot()
{
    Serial.println("[OTA_TASK] Update requested from AP Mode -> setting ota_pending = 1 and rebooting.");
    OTA_setPending(true);
    APMode_app_stop();
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP.restart();
}

void OTA_app(void* pvParameters)
{
    if (!OTA_app_isActive())
    {
        OTAAppHandle = NULL;
        vTaskDelete(NULL);
        return;
    }

    Serial.println("[OTA_TASK] Update check pending — waiting for Wi-Fi...");

    unsigned long waitStart = millis();
    while (!WiFi_isConnected())
    {
        if (millis() - waitStart >= OTA_WIFI_WAIT_TIMEOUT_MS)
        {
            Serial.println("[OTA_TASK] Wi-Fi timeout during OTA wait. Clearing flag and restarting normally.");
            OTA_setPending(false);
            OTAProgress err = { OTAState::Error, 0, "Wi-Fi timeout", "Restarting normally..." };
            updateProgress(err);
            vTaskDelay(pdMS_TO_TICKS(2000));
            ESP.restart();
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    bool ok = OTA_runUpdate(updateProgress);

    OTAProgress finalState = {};
    OTA_app_getProgress(&finalState);

    if (ok && finalState.state == OTAState::Success)
    {
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
    else
    {
        // Already up to date or error -> ota_pending is already 0; reboot cleanly into normal mode
        vTaskDelay(pdMS_TO_TICKS(2200));
    }

    ESP.restart();
}
