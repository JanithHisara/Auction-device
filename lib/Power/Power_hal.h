#ifndef POWER_HAL_H
#define POWER_HAL_H

// =========================================================================
// Hardware Pin Definitions for Power Management
// =========================================================================

#define LATCH_ON_PIN        4   // Hardware MOSFET Power Latch (Active HIGH holds battery power ON)
#define LATCH_ISR_PIN      14   // Physical Power Button input (Active HIGH when button is pressed)
#define POWER_ENABLE_PIN   12   // Peripheral power rail enable (Sensors, display, etc.)
#define LCD_BACKLIGHT_PIN   2   // LCD screen backlight (Active HIGH)

// =========================================================================
// Timing Configurations (in milliseconds)
// =========================================================================

#define POWER_ON_HOLD_MS    2000 // 2 seconds long press to power ON
#define POWER_OFF_HOLD_MS   3000 // 3 seconds long press to power OFF

#endif // POWER_HAL_H
