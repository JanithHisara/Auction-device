#ifndef DISPLAY_APP_H
#define DISPLAY_APP_H

#if !defined(DISPLAY_APP_NATIVE_TEST)
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#endif

// =========================================================================
// Screen State Enumeration
// =========================================================================

typedef enum {
    SCREEN_BOOT         = 0,  // Splash / boot screen (2 s)
    SCREEN_WIFI_WAIT    = 1,  // "Connecting WiFi..." spinner
    SCREEN_AUCTION_LIST = 2,  // Up to 5 auctions, NEXT/PREV navigable
    SCREEN_NFC_SCAN     = 3,  // NFC card detected / reading card…
    SCREEN_ITEM         = 4,  // Active item detail + live bid data
    SCREEN_AP_MODE      = 5,  // Access-Point mode info panel
    SCREEN_PIN          = 6,
    SCREEN_LOADING      = 7,
    SCREEN_BID_ENTRY    = 8,
    SCREEN_BID_STATUS   = 9,
    SCREEN_OTA          = 10, // GitHub OTA update progress screen
} DisplayScreen;

// =========================================================================
// FreeRTOS Task & Queue Handles
// =========================================================================

#if !defined(DISPLAY_APP_NATIVE_TEST)
extern TaskHandle_t DisplayAppHandle;

// =========================================================================
// FreeRTOS Task Entry Point
// =========================================================================

void Display_app(void *pvParameters);
bool Display_app_init(); // Create command queue before starting application tasks.
#endif

#endif // DISPLAY_APP_H
