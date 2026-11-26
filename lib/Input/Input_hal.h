#ifndef INPUT_HAL_H
#define INPUT_HAL_H

#include <Arduino.h>

// =========================================================================
// I2C Bus & MCP23017 IO Expander (Keypad)
// =========================================================================

#define I2C_SDA_PIN           16  // ESP32 I2C SDA
#define I2C_SCL_PIN           17  // ESP32 I2C SCL
#define MCP23017_I2C_ADDR   0x20  // MCP23017 I2C Address

// MCP23017 Internal Registers (IOCON.BANK = 0 default)
#define MCP_IODIRA          0x00  // Port A Direction (1=Input, 0=Output)
#define MCP_GPPUA           0x0C  // Port A Pull-up Resistor Configuration
#define MCP_GPIOA           0x12  // Port A Pin Input Values
#define MCP_OLATA           0x14  // Port A Output Latch

// 4x4 Matrix Keypad Map
// Rows: GPA0, GPA1, GPA2, GPA3 (Inputs with internal pull-ups)
// Cols: GPA4, GPA5, GPA6, GPA7 (Outputs driven LOW sequentially)
const char KEYPAD_MAP[4][4] = {
    { 'A', '1', '2', '3' },
    { 'B', '4', '5', '6' },
    { 'C', '7', '8', '9' },
    { 'D', '*', '0', '#' }
};

// =========================================================================
// Physical Navigation Keys (Direct ESP32 GPIOs)
// Active LOW (pressed = LOW, unpressed = HIGH with external pull-ups)
// =========================================================================

#define KEY_OK_1              35  // SW20 (Confirm / Select)
#define KEY_AP_MODE           34  // SW22 (Config / AP Mode)
#define KEY_NEXT              27  // SW17 (Next Page / Down)
#define KEY_PREV              36  // SW18 (Previous Page / Up)
#define KEY_OK_2              32  // SW21 (Confirm Secondary)
#define KEY_CANCEL            25  // SW19 (Back / Cancel)

#define INPUT_DEBOUNCE_MS     50  // Debounce delay
#define INPUT_POLL_INTERVAL_MS 5  // Direct GPIO button polling period.
#define INPUT_KEYPAD_INTERVAL_MS 10 // Keypad matrix scan period on the shared I2C bus.

#endif // INPUT_HAL_H

