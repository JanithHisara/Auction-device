#include "Power_driver.h"
#include "Buzzer_driver.h"
#include "Input_hal.h"

static bool s_apModeBootRequested = false;

bool Power_wasAPModeRequestedAtBoot()
{
    return s_apModeBootRequested;
}

// =========================================================================
// Low-Level Driver Function Implementations
// =========================================================================

void Power_initPins()
{
    // Configure power button pin as INPUT (PCB has external pull/divider network)
    pinMode(LATCH_ISR_PIN, INPUT);

    // Immediately latch power ON so the device does not brownout or die
    pinMode(LATCH_ON_PIN, OUTPUT);
    digitalWrite(LATCH_ON_PIN, HIGH);

    // Immediately power on peripherals and LCD backlight
    pinMode(POWER_ENABLE_PIN, OUTPUT);
    digitalWrite(POWER_ENABLE_PIN, HIGH);

    pinMode(LCD_BACKLIGHT_PIN, OUTPUT);
    digitalWrite(LCD_BACKLIGHT_PIN, HIGH);
}

// Checks if the power button is held for 2 seconds (2000ms) to turn ON
bool Power_checkPowerOn()
{
    Power_initPins();
    pinMode(KEY_AP_MODE, INPUT);
    s_apModeBootRequested = (digitalRead(KEY_AP_MODE) == LOW);

    esp_reset_reason_t reason = esp_reset_reason();

    // 1. If restarted via software reboot, watchdog, or external EN reset:
    if (reason != ESP_RST_POWERON)
    {
        Serial.printf("\n[POWER] Device restarted (reset reason: %d). Bypassing 2s hold requirement.\n", (int)reason);
        Power_latchOn();
        Buzzer_playPowerOnSound();
        return true;
    }

    // 2. If cold boot, but power button is not pressed at t=0 (e.g. plugged into USB power):
    if (!Power_isButtonPressed())
    {
        Serial.println("\n[POWER] USB / External power detected at boot. Locking power ON.");
        Power_latchOn();
        Buzzer_playPowerOnSound();
        return true;
    }

    // 3. User pressed the physical button to turn ON: Enforce 2-second hold
    Serial.println("\n[POWER] Device booting from button press. Hold power button for 2s to turn ON...");
    Serial.flush();

    unsigned long startTime = millis();
    unsigned long lastPrint = 0;

    while (millis() - startTime < POWER_ON_HOLD_MS)
    {
        if (digitalRead(KEY_AP_MODE) == LOW)
        {
            s_apModeBootRequested = true;
        }

        // If button is released before 2 seconds:
        if (!Power_isButtonPressed())
        {
            Serial.println("[POWER] Button released before 2s! Aborting power-on.");
            Serial.flush();
            Power_shutdown();
            return false;
        }

        // Print progress every 500ms
        if (millis() - lastPrint >= 500)
        {
            lastPrint = millis();
            Serial.printf("[POWER] Holding to turn ON: %.1fs / 2.0s\n", (millis() - startTime) / 1000.0f);
            Serial.flush();
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }

    if (digitalRead(KEY_AP_MODE) == LOW)
    {
        s_apModeBootRequested = true;
    }

    // 2-second hold verified -> lock latch HIGH!
    Power_latchOn();

    // Play startup chime
    Buzzer_playPowerOnSound();

    Serial.println("\n=================================================");
    Serial.println("  >>> 2s HELD: DEVICE IS NOW POWERED ON! <<<     ");
    Serial.println("  (Still pressing? That's OK! System continues.) ");
    Serial.println("=================================================");
    Serial.printf("[DRIVER] Latch Pin (GPIO %d) -> LOCKED HIGH\n", LATCH_ON_PIN);
    Serial.printf("[DRIVER] Peripheral Power (GPIO %d) -> HIGH\n", POWER_ENABLE_PIN);
    Serial.printf("[DRIVER] LCD Backlight (GPIO %d) -> HIGH\n", LCD_BACKLIGHT_PIN);
    Serial.println("=================================================\n");
    Serial.flush();

    return true;
}

// Drives latch HIGH and enables peripheral rails
void Power_latchOn()
{
    pinMode(LATCH_ON_PIN, OUTPUT);
    digitalWrite(LATCH_ON_PIN, HIGH);

    pinMode(POWER_ENABLE_PIN, OUTPUT);
    digitalWrite(POWER_ENABLE_PIN, HIGH);

    pinMode(LCD_BACKLIGHT_PIN, OUTPUT);
    digitalWrite(LCD_BACKLIGHT_PIN, HIGH);

    // Allow peripheral power rail (LCD, NFC, sensors) to stabilize
    vTaskDelay(pdMS_TO_TICKS(50));
}

// Hardware shutdown procedure (3s hold)
void Power_shutdown()
{
    Serial.println("\n=================================================");
    Serial.println("  >>> SHUTTING DOWN DEVICE NOW <<<               ");
    Serial.println("  (Outputs forced LOW until finger is released)  ");
    Serial.println("=================================================");
    Serial.flush();

    // 1. Play power-off tone before cutting power
    Buzzer_playPowerOffSound();

    // 2. Immediately turn off backlight and peripherals so device appears OFF
    digitalWrite(LCD_BACKLIGHT_PIN, LOW);
    digitalWrite(POWER_ENABLE_PIN, LOW);

    // 3. Drop power latch to cut battery circuit
    pinMode(LATCH_ON_PIN, OUTPUT);
    digitalWrite(LATCH_ON_PIN, LOW);
    Serial.println("[POWER] Latch dropped (GPIO 4 LOW). Power cut.");
    Serial.flush();

    // 4. Keep latch and outputs forced LOW continuously.
    // The exact moment the user releases their finger, physical power dies completely!
    while (1)
    {
        digitalWrite(LATCH_ON_PIN, LOW);
        digitalWrite(POWER_ENABLE_PIN, LOW);
        digitalWrite(LCD_BACKLIGHT_PIN, LOW);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// Returns true if the physical power button is currently pressed
bool Power_isButtonPressed()
{
    return (digitalRead(LATCH_ISR_PIN) == HIGH);
}

// Heartbeat printout for monitoring
void Power_printHeartbeat()
{
    Serial.printf("[RUNNING] Uptime: %lu s | Latch: ON | Power button armed (Hold 3s to turn OFF)\n", 
                  millis() / 1000);
    Serial.flush();
}
