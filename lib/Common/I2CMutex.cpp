#include "I2CMutex.h"
#include <Wire.h>

SemaphoreHandle_t i2cMutex = NULL;
static portMUX_TYPE s_priorityMux = portMUX_INITIALIZER_UNLOCKED;
static unsigned s_keypadWaiters = 0;

void I2C_mutex_init()
{
    if (i2cMutex == NULL)
    {
        i2cMutex = xSemaphoreCreateMutex();
    }

    // Enable pull-ups on SDA (16) and SCL (17) to prevent floating I2C bus lines
    pinMode(16, INPUT_PULLUP);
    pinMode(17, INPUT_PULLUP);

    // Explicitly initialize the I2C hardware bus on SDA: GPIO 16, SCL: GPIO 17
    Wire.begin(16, 17);
    Wire.setClock(100000); // 100 kHz standard I2C clock
    Wire.setTimeOut(20); // Bound faulty transfers; NFC never reads before RDY.

    Serial.println("[I2C_MUTEX] I2C Bus cleanly initialized on SDA: 16, SCL: 17.");
    Serial.flush();
}

bool I2C_lock(TickType_t waitTicks)
{
    if (i2cMutex == NULL)
    {
        I2C_mutex_init();
    }
    return (xSemaphoreTake(i2cMutex, waitTicks) == pdTRUE);
}

void I2C_unlock()
{
    if (i2cMutex != NULL)
    {
        xSemaphoreGive(i2cMutex);
    }
}

bool I2C_lockKeypad(TickType_t waitTicks)
{
    portENTER_CRITICAL(&s_priorityMux);
    ++s_keypadWaiters;
    portEXIT_CRITICAL(&s_priorityMux);
    bool acquired = I2C_lock(waitTicks);
    portENTER_CRITICAL(&s_priorityMux);
    --s_keypadWaiters;
    portEXIT_CRITICAL(&s_priorityMux);
    return acquired;
}

bool I2C_lockBackground()
{
    portENTER_CRITICAL(&s_priorityMux);
    bool keypadWaiting = s_keypadWaiters != 0;
    portEXIT_CRITICAL(&s_priorityMux);
    if (keypadWaiting || !i2cMutex || xSemaphoreTake(i2cMutex, 0) != pdTRUE) return false;
    portENTER_CRITICAL(&s_priorityMux);
    keypadWaiting = s_keypadWaiters != 0;
    portEXIT_CRITICAL(&s_priorityMux);
    if (keypadWaiting) { I2C_unlock(); return false; }
    return true;
}
