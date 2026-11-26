#ifndef BUZZER_HAL_H
#define BUZZER_HAL_H

// =========================================================================
// Hardware Pin Definition for Buzzer
// Microcontroller: ESP32-WROOM-32
// Pin 33 is connected to the Piezo Buzzer
// =========================================================================

#define BUZZER_PIN              33  // Piezo Buzzer GPIO pin

// LEDC PWM Configuration
#define BUZZER_PWM_CHANNEL       0  // LEDC PWM Channel 0
#define BUZZER_PWM_RESOLUTION    8  // 8-bit PWM timer resolution (0-255)

#endif // BUZZER_HAL_H

