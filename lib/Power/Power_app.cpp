#include "Power_app.h"

// =========================================================================
// FreeRTOS Application / Task Implementation
// =========================================================================

TaskHandle_t PowerAppHandle = NULL;

void Power_app(void *pvParameters)
{
    bool powerOnButtonReleased = false;
    unsigned long pressStartTime = 0;
    unsigned long lastHoldPrint = 0;

    Serial.println("[POWER_TASK] Power management task running on FreeRTOS.");
    Serial.flush();

    while (1)
    {
        // 1. Maintain hardware latch HIGH to keep power on
        digitalWrite(LATCH_ON_PIN, HIGH);

        // 2. Handle initial power-on press
        // If the user is still holding the button from turning ON, ignore it!
        if (!powerOnButtonReleased)
        {
            if (!Power_isButtonPressed())
            {
                powerOnButtonReleased = true;
                Serial.println("[POWER_TASK] Power-on button released. Button is now armed for power-off.");
                Serial.flush();
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        // 3. Normal Runtime: Check for 3-second shutdown hold
        if (Power_isButtonPressed())
        {
            if (pressStartTime == 0)
            {
                pressStartTime = millis();
                lastHoldPrint = millis();
                Serial.println("[POWER_BTN] Button pressed! Keep holding for 3s to turn OFF...");
                Serial.flush();
            }
            else
            {
                unsigned long heldDuration = millis() - pressStartTime;

                // Live progress feedback every 500ms
                if (millis() - lastHoldPrint >= 500)
                {
                    lastHoldPrint = millis();
                    Serial.printf("[POWER_BTN] Holding to turn OFF: %.1fs / 3.0s\n", heldDuration / 1000.0f);
                    Serial.flush();
                }

                // If held for 3 seconds or longer -> TRIGGER SHUTDOWN
                if (heldDuration >= POWER_OFF_HOLD_MS)
                {
                    Power_shutdown();
                    vTaskDelete(NULL);
                }
            }
        }
        else
        {
            // Button is not pressed
            if (pressStartTime != 0)
            {
                unsigned long duration = millis() - pressStartTime;
                Serial.printf("[POWER_BTN] Released after %lu ms (< 3s). Shutdown cancelled.\n", duration);
                Serial.flush();
                pressStartTime = 0;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
