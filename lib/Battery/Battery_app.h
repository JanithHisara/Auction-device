#ifndef BATTERY_APP_H
#define BATTERY_APP_H

#include <Arduino.h>
#include "Battery_driver.h"

// =========================================================================
// FreeRTOS Application / Task Declarations
// =========================================================================

extern TaskHandle_t BatteryAppHandle;
extern QueueHandle_t BatteryQueue;

void Battery_app(void *pvParameters);
bool Battery_isLowBattery();
bool Battery_readUpdate(BatteryData* outData);

#endif // BATTERY_APP_H
