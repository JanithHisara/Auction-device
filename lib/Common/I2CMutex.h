#ifndef I2C_MUTEX_H
#define I2C_MUTEX_H

#include <Arduino.h>

// =========================================================================
// Shared FreeRTOS Mutex for I2C Bus (SDA GPIO 16, SCL GPIO 17)
// Keypad (0x20) has priority; NFC (0x24) and fuel gauge (0x36) use brief background locks.
// =========================================================================

extern SemaphoreHandle_t i2cMutex;

void I2C_mutex_init();
bool I2C_lock(TickType_t waitTicks = pdMS_TO_TICKS(100));
bool I2C_lockKeypad(TickType_t waitTicks = pdMS_TO_TICKS(2));
bool I2C_lockBackground(); // Never waits; yields to pending keypad requests.
void I2C_unlock();

#endif // I2C_MUTEX_H

