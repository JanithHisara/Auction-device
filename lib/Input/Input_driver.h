#ifndef INPUT_DRIVER_H
#define INPUT_DRIVER_H

#include <Arduino.h>
#include "Input_hal.h"

// =========================================================================
// Input Event Types
// =========================================================================

typedef enum {
    INPUT_NONE = 0,
    INPUT_KEYPAD_CHAR,  // Character from 4x4 matrix: '0'-'9', 'A'-'D', '*', '#'
    INPUT_BTN_NEXT,     // Right button, GPIO 27
    INPUT_BTN_PREV,     // Left button, GPIO 36
    INPUT_BTN_OK,       // SW20 / SW21 Confirm
    INPUT_BTN_CANCEL,   // SW19 Cancel / Back
    INPUT_BTN_AP_MODE   // SW22 Config / AP Mode
} InputEventType;

struct InputEvent {
    InputEventType type;
    char keyChar;       // Holds '1', '2', etc. when type == INPUT_KEYPAD_CHAR
};

// =========================================================================
// Driver Function Declarations
// =========================================================================

bool Input_init();
char Input_scanKeypad();
bool Input_scanButtons(InputEvent* event);
bool Input_poll(InputEvent* event);

#endif // INPUT_DRIVER_H

