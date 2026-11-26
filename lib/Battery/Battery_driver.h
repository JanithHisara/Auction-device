#ifndef BATTERY_DRIVER_H
#define BATTERY_DRIVER_H

#include <Arduino.h>
#include "Battery_hal.h"

// =========================================================================
// Battery Telemetry Structure
// =========================================================================

struct BatteryData {
    float percentage;     // State of Charge: 0.0% to 100.0%
    float voltage;        // Cell Voltage in Volts (V)
    float chargeRate;     // Unused in V2 mechanism (0.0f)
    bool isCharging;      // Unused in V2 mechanism (false)
    bool isConnected;     // True if MAX17048 responded on I2C
    uint16_t version;     // IC Version register (0x08)
};

// =========================================================================
// Low-Level Driver Prototypes
// =========================================================================

bool Battery_readAll(BatteryData* outData);

#endif // BATTERY_DRIVER_H
