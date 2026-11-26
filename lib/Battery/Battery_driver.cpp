#include "Battery_driver.h"
#include "I2CMutex.h"
#include <Wire.h>

static bool s_max17048Ready = false;
static uint16_t s_version = 0;
static bool s_isCharging = false;

// =========================================================================
// Internal Helper: 16-Bit I2C Register Read (Exact V2 maxRead16)
// =========================================================================

static bool maxRead16(uint8_t reg, uint16_t& val)
{
    Wire.beginTransmission(MAX17048_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;      // repeated start
    if (Wire.requestFrom((uint8_t)MAX17048_ADDR, (uint8_t)2) != 2) return false;
    uint8_t hi = Wire.read();
    uint8_t lo = Wire.read();
    val = ((uint16_t)hi << 8) | lo;
    return true;
}

// =========================================================================
// Driver Implementation (Exact V2 Mechanism: Presence Check Only, No Reset)
// =========================================================================

bool Battery_readAll(BatteryData* outData)
{
    if (outData == NULL) return false;
    memset(outData, 0, sizeof(BatteryData));

    uint16_t rawV = 0;
    uint16_t rawS = 0;
    uint16_t ver = 0;
    bool ok = false;

    if (!I2C_lock(pdMS_TO_TICKS(100)))
    {
        s_max17048Ready = false;
        return false;
    }

    if (!s_max17048Ready)
    {
        // Presence check only: read the VERSION register (0x08). No reset.
        ok = maxRead16(MAX17048_REG_VERSION, ver) &&
             ((ver & MAX17048_VERSION_MASK) == MAX17048_VERSION_EXPECTED);
        s_max17048Ready = ok;
        if (ok)
        {
            s_version = ver;
        }
    }

    ok = s_max17048Ready &&
         maxRead16(MAX17048_REG_VCELL, rawV) &&
         maxRead16(MAX17048_REG_SOC, rawS);

    I2C_unlock();

    if (!ok)
    {
        s_max17048Ready = false; // retry detection next loop
        outData->isConnected = false;
        return false;
    }

    float voltage = rawV * MAX17048_VCELL_LSB_VOLTS; // VCELL: 78.125 uV per LSB
    float soc     = rawS / MAX17048_SOC_DIVISOR;     // SOC: high byte = %, low byte = 1/256 %
    Serial.printf("Voltage: %.3f V | SOC: %.2f%%\n", voltage, soc);

    uint8_t batteryPercent = (uint8_t)constrain((int)(soc + 0.5f), 0, 100);

    if (!s_isCharging && voltage >= BATTERY_CHARGING_VOLTAGE_ON)
    {
        s_isCharging = true;
    }
    else if (s_isCharging && voltage < BATTERY_CHARGING_VOLTAGE_OFF)
    {
        s_isCharging = false;
    }

    outData->percentage = (float)batteryPercent;
    outData->voltage = voltage;
    outData->chargeRate = 0.0f;
    outData->isCharging = s_isCharging;
    outData->isConnected = true;
    outData->version = s_version;

    return true;
}
