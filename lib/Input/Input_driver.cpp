#include "Input_driver.h"
#include "I2CMutex.h"
#include <Wire.h>

static bool mcpDetected = false;
static bool s_keypadSampleValid = true;

// =========================================================================
// Helper I2C Functions for MCP23017
// =========================================================================

static void writeMCPRegister(uint8_t reg, uint8_t value)
{
    if (!mcpDetected) return;

    Wire.beginTransmission(MCP23017_I2C_ADDR);
    Wire.write(reg);
    Wire.write(value);
    if (Wire.endTransmission() != 0) s_keypadSampleValid = false;
}

static uint8_t readMCPRegister(uint8_t reg)
{
    if (!mcpDetected) return 0xFF;

    Wire.beginTransmission(MCP23017_I2C_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission() != 0)
    {
        s_keypadSampleValid = false;
        return 0xFF;
    }

    if (Wire.requestFrom((uint8_t)MCP23017_I2C_ADDR, (uint8_t)1) != 1)
    {
        s_keypadSampleValid = false;
        return 0xFF;
    }

    if (Wire.available())
    {
        return Wire.read();
    }
    s_keypadSampleValid = false;
    return 0xFF;
}

// =========================================================================
// Driver Initialization
// =========================================================================

bool Input_init()
{
    // Acquire I2C bus mutex before probing MCP23017
    bool ownsBus = I2C_lockKeypad(pdMS_TO_TICKS(100));

    // Probe MCP23017 at I2C address 0x20
    if (ownsBus) Wire.beginTransmission(MCP23017_I2C_ADDR);
    if (ownsBus && Wire.endTransmission() == 0)
    {
        mcpDetected = true;
        Serial.println("[INPUT_DRIVER] MCP23017 4x4 Keypad Expander detected at 0x20.");

        // GPA0..3: Inputs (Rows), GPA4..7: Outputs (Columns) -> 0x0F
        writeMCPRegister(MCP_IODIRA, 0x0F);

        // Enable internal pull-ups on GPA0..3 -> 0x0F
        writeMCPRegister(MCP_GPPUA, 0x0F);

        // Set all columns HIGH initially -> 0xF0
        writeMCPRegister(MCP_OLATA, 0xF0);
    }
    else
    {
        mcpDetected = false;
        Serial.println("[INPUT_DRIVER] MCP23017 not detected at 0x20. Keypad disabled.");
    }
    Serial.flush();

    if (ownsBus) I2C_unlock();

    // 2. Initialize Physical Navigation Buttons
    pinMode(KEY_OK_1, INPUT);
    pinMode(KEY_AP_MODE, INPUT);
    pinMode(KEY_NEXT, INPUT);
    pinMode(KEY_PREV, INPUT);
    pinMode(KEY_OK_2, INPUT_PULLUP);
    pinMode(KEY_CANCEL, INPUT_PULLUP);

    return true;
}

// =========================================================================
// Keypad Scanning
// =========================================================================

char Input_scanKeypad()
{
    s_keypadSampleValid = true;
    if (!mcpDetected) return 0;

    if (!I2C_lockKeypad()) { s_keypadSampleValid = false; return 0; }

    char detectedKey = 0;

    // Scan each column (GPA4..7)
    for (uint8_t col = 0; col < 4; col++)
    {
        // Drive column 'col' LOW (0), keep others HIGH
        uint8_t colMask = ~(1 << (col + 4)) & 0xF0;
        writeMCPRegister(MCP_OLATA, colMask);
        if (!s_keypadSampleValid) break;

        // Read rows (GPA0..3)
        uint8_t rowData = readMCPRegister(MCP_GPIOA) & 0x0F;
        if (!s_keypadSampleValid) break;

        // Check if any row is pulled LOW
        for (uint8_t row = 0; row < 4; row++)
        {
            if ((rowData & (1 << row)) == 0)
            {
                detectedKey = KEYPAD_MAP[row][col];
                break;
            }
        }

        if (detectedKey != 0) break;
    }

    // Reset columns to HIGH
    if (s_keypadSampleValid) writeMCPRegister(MCP_OLATA, 0xF0);

    I2C_unlock();

    return detectedKey;
}

// =========================================================================
// Physical Navigation Buttons Scanning
// =========================================================================

bool Input_scanButtons(InputEvent* event)
{
    if (!event) return false;

    // Check right / next button (GPIO 27, active LOW).
    if (digitalRead(KEY_NEXT) == LOW)
    {
        event->type = INPUT_BTN_NEXT;
        event->keyChar = 0;
        return true;
    }

    // Check left / previous button (GPIO 36, active LOW).
    if (digitalRead(KEY_PREV) == LOW)
    {
        event->type = INPUT_BTN_PREV;
        event->keyChar = 0;
        return true;
    }

    // Check SW20 / SW21 Confirm / OK (Active LOW)
    if (digitalRead(KEY_OK_1) == LOW || digitalRead(KEY_OK_2) == LOW)
    {
        event->type = INPUT_BTN_OK;
        event->keyChar = 0;
        return true;
    }

    // Check SW19 Cancel / Back (Active LOW)
    if (digitalRead(KEY_CANCEL) == LOW)
    {
        event->type = INPUT_BTN_CANCEL;
        event->keyChar = 0;
        return true;
    }

    // Check SW22 Config / AP Mode (Active LOW)
    if (digitalRead(KEY_AP_MODE) == LOW)
    {
        event->type = INPUT_BTN_AP_MODE;
        event->keyChar = 0;
        return true;
    }

    return false;
}

// =========================================================================
// Unified Polling (Keypad + Buttons)
// =========================================================================

bool Input_poll(InputEvent* event)
{
    if (!event) return false;
    static InputEvent candidate = {INPUT_NONE, 0};
    static InputEvent stable = {INPUT_NONE, 0};
    static uint32_t changedAt = 0;
    static uint32_t lastKeypadScan = 0;
    static char lastKey = 0;
    uint32_t now = millis();
    InputEvent sample = {INPUT_NONE, 0};
    // Direct GPIO buttons are checked every poll, independently of I2C availability.
    if (!Input_scanButtons(&sample)) {
        if (now - lastKeypadScan >= INPUT_KEYPAD_INTERVAL_MS) {
            lastKeypadScan = now;
            char key = Input_scanKeypad();
            if (!s_keypadSampleValid) { *event = {INPUT_NONE, 0}; return false; }
            lastKey = key;
        }
        if (lastKey) { sample.type = INPUT_KEYPAD_CHAR; sample.keyChar = lastKey; }
    }
    if (sample.type != candidate.type || sample.keyChar != candidate.keyChar) {
        candidate = sample;
        changedAt = now;
    }
    if (now - changedAt >= INPUT_DEBOUNCE_MS &&
        (stable.type != candidate.type || stable.keyChar != candidate.keyChar)) {
        stable = candidate;
        if (stable.type != INPUT_NONE) { *event = stable; return true; }
    }
    *event = {INPUT_NONE, 0};
    return false; // A held key produces one event until it is released.
}
