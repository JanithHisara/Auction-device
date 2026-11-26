#ifndef POWER_DRIVER_H
#define POWER_DRIVER_H

#include <Arduino.h>
#include "Power_hal.h"

// =========================================================================
// Low-Level Driver Function Declarations
// =========================================================================

void Power_initPins();
bool Power_checkPowerOn();
bool Power_wasAPModeRequestedAtBoot();
void Power_latchOn();
void Power_shutdown();
bool Power_isButtonPressed();
void Power_printHeartbeat();

#endif // POWER_DRIVER_H
