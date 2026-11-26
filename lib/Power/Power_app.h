#ifndef POWER_APP_H
#define POWER_APP_H

#include <Arduino.h>
#include "Power_driver.h"

// =========================================================================
// FreeRTOS Application / Task Declarations
// =========================================================================

extern TaskHandle_t PowerAppHandle;

void Power_app(void *pvParameters);

#endif // POWER_APP_H
