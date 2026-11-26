#include "Buzzer_app.h"

TaskHandle_t BuzzerAppHandle = NULL;
QueueHandle_t BuzzerQueue = NULL;

void Buzzer_app_init()
{
    Buzzer_init();
    if (BuzzerQueue == NULL)
    {
        BuzzerQueue = xQueueCreate(5, sizeof(BuzzerSoundCommand));
    }
}

void Buzzer_sendSoundCmd(BuzzerSoundCommand cmd)
{
    if (BuzzerQueue != NULL)
    {
        xQueueSend(BuzzerQueue, &cmd, 0);
    }
}

void Buzzer_app(void *pvParameters)
{
    Buzzer_app_init();
    Serial.println("[BUZZER_TASK] Buzzer service running on FreeRTOS.");
    Serial.flush();

    BuzzerSoundCommand cmd;

    while (1)
    {
        // Block until a sound command arrives in the queue
        if (xQueueReceive(BuzzerQueue, &cmd, portMAX_DELAY) == pdTRUE)
        {
            switch (cmd)
            {
                case BUZZER_CMD_POWER_ON:
                    Serial.println("[BUZZER] Playing Power-ON chime...");
                    Serial.flush();
                    Buzzer_playPowerOnSound();
                    break;

                case BUZZER_CMD_POWER_OFF:
                    Serial.println("[BUZZER] Playing Power-OFF sound...");
                    Serial.flush();
                    Buzzer_playPowerOffSound();
                    break;

                case BUZZER_CMD_BEEP:
                    Buzzer_playTone(2400, 30);
                    break;

                case BUZZER_CMD_SUCCESS:
                    Buzzer_playTone(2000, 70);
                    vTaskDelay(pdMS_TO_TICKS(40));
                    Buzzer_playTone(2800, 100);
                    break;

                case BUZZER_CMD_ERROR:
                    Buzzer_playTone(800, 120);
                    vTaskDelay(pdMS_TO_TICKS(40));
                    Buzzer_playTone(500, 180);
                    break;

                default:
                    break;
            }
        }
    }
}

