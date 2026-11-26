#include "Input_app.h"
#include "Buzzer_app.h"

TaskHandle_t InputAppHandle = NULL;
QueueHandle_t InputQueue = NULL;

void Input_app(void* pvParameters)
{
    Input_init();
    InputQueue = xQueueCreate(10, sizeof(InputEvent));
    if (!InputQueue) {
        Serial.println("[INPUT_TASK] Cannot allocate input queue.");
        vTaskDelete(NULL);
        return;
    }
    InputEvent event;
    while (true) {
        if (Input_poll(&event)) {
            Buzzer_sendSoundCmd(BUZZER_CMD_BEEP);
            // Display_app alone interprets events and owns navigation.
            xQueueSend(InputQueue, &event, 0);
        }
        vTaskDelay(pdMS_TO_TICKS(INPUT_POLL_INTERVAL_MS));
    }
}

bool Input_readEvent(InputEvent* outEvent, TickType_t waitTicks)
{
    return InputQueue && outEvent && xQueueReceive(InputQueue, outEvent, waitTicks) == pdTRUE;
}
