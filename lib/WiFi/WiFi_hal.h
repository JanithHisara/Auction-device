#ifndef WIFI_HAL_H
#define WIFI_HAL_H

// =========================================================================
// Wi-Fi Configuration
// Set your Wi-Fi SSID and Password here (supports home router or mobile
// hotspot)
// =========================================================================

#define DEFAULT_WIFI_SSID "SLT-Fiber-2.4G_2880" // Change to your Wi-Fi SSID
#define DEFAULT_WIFI_PASS "coin6657"            // Change to your Wi-Fi Password

// Connection parameters
#define WIFI_RETRY_INTERVAL_MS 500
#define WIFI_MAX_RETRIES 25
#define WIFI_CHECK_INTERVAL_MS 3000

#endif // WIFI_HAL_H
