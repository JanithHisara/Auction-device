#ifndef BATTERY_HAL_H
#define BATTERY_HAL_H

#include <Arduino.h>

// =========================================================================
// MAX17048 Fuel Gauge Hardware & Register Definitions
// (Mechanism matched to Auction Device V2)
// =========================================================================

#define MAX17048_ADDR                 0x36       // 7-bit I2C Slave Address
#define MAX17048_REG_VCELL            0x02       // ADC measurement of cell voltage (R)
#define MAX17048_REG_SOC              0x04       // Battery State-of-Charge percentage (R)
#define MAX17048_REG_VERSION          0x08       // IC production version (R)

#define MAX17048_VERSION_MASK         0xFFF0     // Version family mask
#define MAX17048_VERSION_EXPECTED     0x0010     // Expected MAX17048/17049 version prefix

// Units & Conversion Multipliers
#define MAX17048_VCELL_LSB_VOLTS      78.125e-6f // VCELL: 78.125 uV per LSB
#define MAX17048_SOC_DIVISOR          256.0f     // SOC: high byte = %, low byte = 1/256 %

// Polling & Alert Thresholds
#define BATTERY_POLL_INTERVAL_MS      5000       // Normal read interval (5s)
#define BATTERY_RETRY_INTERVAL_MS     1000       // Retry interval on detection/read failure (1s)
#define BATTERY_WARN_LOW_PERCENT      20.0f      // Low battery warning threshold
#define BATTERY_CHARGING_VOLTAGE_ON   4.185f     // Voltage >= 4.185V indicates charger plugged in
#define BATTERY_CHARGING_VOLTAGE_OFF  4.150f     // Hysteresis floor to turn charging mark off

#endif // BATTERY_HAL_H
