#include <Arduino.h>
#include "I2CMutex.h"
#include "Power_app.h"
#include "Buzzer_app.h"
#include "Display_app.h"
#include "Input_app.h"
#include "NFC_app.h"
#include "Battery_app.h"
#include "WiFi_app.h"
#include "AuctionAPI_app.h"
#include "APMode_app.h"
#include "OTA_app.h"
#include "WebLog.h"

// =========================================================================
// AUCTIONHUB HARDWARE DEVICE - FREERTOS MAIN
// =========================================================================

void setup()
{
    // Step 1: Immediately lock latch ON and power peripherals
    Power_initPins();

    // Step 2: Initialize Serial monitor
    Serial.begin(115200);
    vTaskDelay(pdMS_TO_TICKS(50));

    Serial.println("\n==========================================");
    Serial.println("   AUCTIONHUB DEVICE - STARTING BOOT      ");
    Serial.println("==========================================");
    Serial.flush();

    // Step 3: Initialize Buzzer hardware
    Buzzer_init();

    // Step 4: Verify 2-second hold to power ON (plays startup sound on success)
    if (!Power_checkPowerOn())
    {
        return;
    }

    // Step 5: System is confirmed ON and peripherals are stable -> Init I2C Bus & Mutex
    I2C_mutex_init();

    // Only enter AP mode if the AP button was held with power at startup
    bool bootApMode = Power_wasAPModeRequestedAtBoot();
    if (bootApMode)
    {
        Serial.println("[BOOT] AP Mode button held at startup -> Starting AP Mode.");
        APMode_app_start();
    }
    else
    {
        OTA_app_init();
    }

    // Allocate cross-task mailboxes before either producer or consumer starts.
    if (!AuctionAPI_app_init() || !Display_app_init())
    {
        Serial.println("[BOOT] Cannot allocate application queues.");
        return;
    }

    Serial.println("==========================================");
    Serial.println("   AUCTIONHUB DEVICE - SYSTEM ACTIVE      ");
    Serial.println("==========================================");
    Serial.flush();

    bool otaMode = (!bootApMode && OTA_app_isActive());

    // Step 4: Spawn FreeRTOS Hardware & UI Tasks
    // Task 1: Power Management Task (monitors 3s power-off hold and keeps latch ON)
    xTaskCreatePinnedToCore(
        Power_app,        // Task function pointer
        "Power_app",      // Task name
        2048,             // Stack depth in words
        NULL,             // Task parameter
        1,                // Priority
        &PowerAppHandle,  // Task handle reference
        0                 // Pinned core (Core 0)
    );

    // Task 2: LVGL TFT Display UI Task
    xTaskCreatePinnedToCore(
        Display_app,      // Task function pointer
        "Display_app",    // Task name
        8192,             // ESP32 task stack size in bytes; LVGL has a separate heap
        NULL,             // Task parameter
        1,                // Priority
        &DisplayAppHandle,// Task handle reference
        1                 // Pinned core (Core 1)
    );

    // Step 5: Spawn FreeRTOS Network Tasks (Core 0)
    // Task 3: Wi-Fi Manager Task
    xTaskCreatePinnedToCore(
        WiFi_app,         // Task function pointer
        "WiFi_app",       // Task name
        4096,             // Stack depth in words
        NULL,             // Task parameter
        1,                // Priority
        &WiFiAppHandle,   // Task handle reference
        0                 // Pinned core (Core 0)
    );

    if (otaMode)
    {
        Serial.println("[BOOT] OTA mode active — skipping keypad, NFC, battery, buzzer, WebLog, and AuctionAPI.");
        xTaskCreatePinnedToCore(
            OTA_app,          // Task function pointer
            "OTA_app",        // Task name
            10240,            // Stack bytes (~4 KB used + 6 KB headroom; keeps heap open for TLS)
            NULL,             // Task parameter
            1,                // Priority
            &OTAAppHandle,    // Task handle reference
            0                 // Pinned core (Core 0)
        );
        return;
    }

    // Normal mode tasks (skipped during OTA update)
    xTaskCreatePinnedToCore(
        Buzzer_app,       // Task function pointer
        "Buzzer_app",     // Task name
        2048,             // Stack depth in words
        NULL,             // Task parameter
        1,                // Priority
        &BuzzerAppHandle, // Task handle reference
        0                 // Pinned core (Core 0)
    );

    xTaskCreatePinnedToCore(
        Input_app,        // Task function pointer
        "Input_app",      // Task name
        3072,             // Stack depth in words
        NULL,             // Task parameter
        3,                // Input runs before display/NFC/battery tasks when ready
        &InputAppHandle,  // Task handle reference
        1                 // Pinned core (Core 1)
    );

    xTaskCreatePinnedToCore(
        NFC_app,          // Task function pointer
        "NFC_app",        // Task name
        3072,             // Stack depth in words
        NULL,             // Task parameter
        1,                // Priority
        &NFCAppHandle,    // Task handle reference
        1                 // Pinned core (Core 1)
    );

    xTaskCreatePinnedToCore(
        Battery_app,          // Task function pointer
        "Battery_app",        // Task name
        3072,                 // Stack depth in words
        NULL,                 // Task parameter
        1,                    // Priority
        &BatteryAppHandle,    // Task handle reference
        1                     // Pinned core (Core 1)
    );

    xTaskCreatePinnedToCore(
        AuctionAPI_app,       // Task function pointer
        "AuctionAPI_app",     // Task name
        10240,                // Stack bytes for WebSocket request and command processing
        NULL,                 // Task parameter
        tskIDLE_PRIORITY,     // Share CPU 0 with IDLE during CPU-heavy TLS operations.
        &AuctionAPIAppHandle, // Task handle reference
        0                     // Pinned core (Core 0)
    );

    WebLog_startTask();

}

void loop()
{
    // In FreeRTOS, loop remains non-blocking
    vTaskDelay(pdMS_TO_TICKS(1000));
}
