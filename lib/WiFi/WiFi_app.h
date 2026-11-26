#ifndef WIFI_APP_H
#define WIFI_APP_H

#include <Arduino.h>
#include "WiFi_driver.h"

// =========================================================================
// FreeRTOS Wi-Fi Application Declarations
// =========================================================================

extern TaskHandle_t WiFiAppHandle;

void WiFi_app(void *pvParameters);
// Requires an SNTP response during this boot, including after watchdog resets.
bool WiFi_app_isTimeSynchronized();
// The Wi-Fi task performs the refresh; callers never start SNTP concurrently.
void WiFi_app_requestTimeSync();

#endif // WIFI_APP_H

