#ifndef NFC_HAL_H
#define NFC_HAL_H

#include <Arduino.h>

// =========================================================================
// PN532 NFC Controller Hardware & Pin Definitions
// =========================================================================

#define NFC_PN532_I2C_ADDR            0x24   // 7-bit I2C Slave Address (default for Adafruit breakout)

// GPIO Pin Assignments
#define NFC_IRQ_PIN                   -1     // Poll I2C RDY; GPIO 33 belongs to the buzzer.
#define NFC_RESET_PIN                 -1     // Reset pin not used (tied HIGH on board)

// Timing Constants
#define NFC_SCAN_INTERVAL_MS          750    // Start a fresh card check every 750 ms.
#define NFC_DRIVER_POLL_MS            10     // Short RDY checks while a command is in flight.
#define NFC_RF_OFF_SETTLE_MS          20     // Power down a selected card before rediscovery.
#define NFC_RF_ON_SETTLE_MS           10
#define NFC_COMMAND_TIMEOUT_MS       350
#define NFC_PRESENCE_MAX_AGE_MS      1800    // Fail closed if fresh checks stop arriving.
#define NFC_RECOVERY_DELAY_MS         100    // Recover a failed read before the presence lease expires.
#define NFC_INIT_RETRY_DELAY_MS       2000   // Delay between driver initialisation retries on failure

#endif // NFC_HAL_H
