#include "Battery_app.h"

TaskHandle_t BatteryAppHandle = NULL;
QueueHandle_t BatteryQueue = NULL;

static BatteryData s_latestData = { -1.0f, 0.0f, 0.0f, false, false, 0 };
static portMUX_TYPE s_batteryMux = portMUX_INITIALIZER_UNLOCKED;

bool Battery_isLowBattery()
{
    portENTER_CRITICAL(&s_batteryMux);
    bool low = (s_latestData.isConnected && s_latestData.percentage >= 0.0f && s_latestData.percentage <= BATTERY_WARN_LOW_PERCENT);
    portEXIT_CRITICAL(&s_batteryMux);
    return low;
}

bool Battery_readUpdate(BatteryData* outData)
{
    return outData && BatteryQueue && xQueueReceive(BatteryQueue, outData, 0) == pdTRUE;
}

void Battery_app(void *pvParameters)
{
    Serial.println("[BATTERY_TASK] Battery fuel gauge monitoring task started on FreeRTOS.");
    Serial.flush();

    if (BatteryQueue == NULL)
    {
        BatteryQueue = xQueueCreate(1, sizeof(BatteryData));
    }
    if (!BatteryQueue)
    {
        Serial.println("[BATTERY] Cannot allocate telemetry queue.");
        vTaskDelete(NULL);
        return;
    }

    BatteryData sample = {0};
    uint8_t shownPercent = 255;
    bool shownCharging = false;

    while (1)
    {
        if (!Battery_readAll(&sample))
        {
            Serial.println("MAX17048 NOT DETECTED / READ FAILED!");
            vTaskDelay(pdMS_TO_TICKS(BATTERY_RETRY_INTERVAL_MS));
            continue;
        }

        portENTER_CRITICAL(&s_batteryMux);
        memcpy(&s_latestData, &sample, sizeof(BatteryData));
        portEXIT_CRITICAL(&s_batteryMux);

        uint8_t currentPercent = (uint8_t)sample.percentage;
        if (currentPercent != shownPercent || sample.isCharging != shownCharging)
        {
            shownPercent = currentPercent;
            shownCharging = sample.isCharging;
            xQueueOverwrite(BatteryQueue, &sample);
        }

        vTaskDelay(pdMS_TO_TICKS(BATTERY_POLL_INTERVAL_MS));
    }
}
