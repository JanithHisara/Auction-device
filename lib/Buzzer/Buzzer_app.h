#ifndef BUZZER_APP_H
#define BUZZER_APP_H

#include <Arduino.h>
#include "Buzzer_driver.h"

// Sound event types
typedef enum {
    BUZZER_CMD_NONE = 0,
    BUZZER_CMD_POWER_ON,
    BUZZER_CMD_POWER_OFF,
    BUZZER_CMD_BEEP,
    BUZZER_CMD_SUCCESS,
    BUZZER_CMD_ERROR
} BuzzerSoundCommand;

extern TaskHandle_t BuzzerAppHandle;
extern QueueHandle_t BuzzerQueue;

void Buzzer_app_init();
void Buzzer_app(void *pvParameters);
void Buzzer_sendSoundCmd(BuzzerSoundCommand cmd);

#endif // BUZZER_APP_H

