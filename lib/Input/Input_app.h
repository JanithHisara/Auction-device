#ifndef INPUT_APP_H
#define INPUT_APP_H

#include <Arduino.h>
#include "Input_driver.h"

// =========================================================================
// FreeRTOS Input Task & Queue Declarations
// =========================================================================

extern TaskHandle_t InputAppHandle;
extern QueueHandle_t InputQueue;

void Input_app(void *pvParameters);
bool Input_readEvent(InputEvent* outEvent, TickType_t waitTicks);

#endif // INPUT_APP_H

