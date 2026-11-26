#include "Buzzer_driver.h"

// =========================================================================
// Buzzer Driver Implementations
// =========================================================================

void Buzzer_init()
{
    ledcSetup(BUZZER_PWM_CHANNEL, 2000, BUZZER_PWM_RESOLUTION);
    ledcAttachPin(BUZZER_PIN, BUZZER_PWM_CHANNEL);
    ledcWrite(BUZZER_PWM_CHANNEL, 0);
}

void Buzzer_playTone(uint32_t freq, uint32_t durationMs)
{
    if (freq > 0)
    {
        ledcAttachPin(BUZZER_PIN, BUZZER_PWM_CHANNEL);
        ledcWriteTone(BUZZER_PWM_CHANNEL, freq);
    }
    else
    {
        ledcWriteTone(BUZZER_PWM_CHANNEL, 0);
    }

    vTaskDelay(pdMS_TO_TICKS(durationMs));
    ledcWriteTone(BUZZER_PWM_CHANNEL, 0);
}

void Buzzer_stop()
{
    ledcWriteTone(BUZZER_PWM_CHANNEL, 0);
    ledcDetachPin(BUZZER_PIN);
    pinMode(BUZZER_PIN, INPUT); // Float pin to eliminate idle power draw
}

// Power ON Sound: Upbeat 3-note chime (C5 -> E5 -> G5)
void Buzzer_playPowerOnSound()
{
    ledcAttachPin(BUZZER_PIN, BUZZER_PWM_CHANNEL);

    uint32_t notes[] = { 523, 659, 784 };   // Musical notes: C5, E5, G5
    uint32_t durations[] = { 70, 70, 130 }; // Note durations in ms

    for (int i = 0; i < 3; i++)
    {
        ledcWriteTone(BUZZER_PWM_CHANNEL, notes[i]);
        vTaskDelay(pdMS_TO_TICKS(durations[i]));
        ledcWriteTone(BUZZER_PWM_CHANNEL, 0);
        vTaskDelay(pdMS_TO_TICKS(25));
    }

    Buzzer_stop();
}

// Power OFF Sound: Descending 2-tone alert (1500 Hz -> 800 Hz)
void Buzzer_playPowerOffSound()
{
    ledcAttachPin(BUZZER_PIN, BUZZER_PWM_CHANNEL);

    ledcWriteTone(BUZZER_PWM_CHANNEL, 1500);
    vTaskDelay(pdMS_TO_TICKS(70));

    ledcWriteTone(BUZZER_PWM_CHANNEL, 800);
    vTaskDelay(pdMS_TO_TICKS(140));

    Buzzer_stop();
}

