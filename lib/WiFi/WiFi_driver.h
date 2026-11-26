#ifndef WIFI_DRIVER_H
#define WIFI_DRIVER_H

#include <Arduino.h>
#include <WiFi.h>
#include "WiFi_hal.h"

// =========================================================================
// Wi-Fi Driver Function Declarations
// =========================================================================

bool WiFi_init(const char* ssid, const char* password);
bool WiFi_isConnected();
String WiFi_getIP();

#endif // WIFI_DRIVER_H

