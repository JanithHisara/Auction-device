#ifndef BUZZER_DRIVER_H
#define BUZZER_DRIVER_H

#include <Arduino.h>
#include "Buzzer_hal.h"

// =========================================================================
// Buzzer Driver Function Declarations
// =========================================================================

void Buzzer_init();
void Buzzer_playTone(uint32_t freq, uint32_t durationMs);
void Buzzer_stop();
void Buzzer_playPowerOnSound();
void Buzzer_playPowerOffSound();

#endif // BUZZER_DRIVER_H

