#include "WiFi_driver.h"
#include "APMode_app.h"

// =========================================================================
// Wi-Fi Driver Implementations
// =========================================================================

bool WiFi_init(const char* ssid, const char* password)
{
    if (APMode_app_isRunning())
    {
        Serial.println("[WIFI_DRIVER] AP Mode is active, aborting STA connection.");
        return false;
    }

    if (ssid == nullptr || strlen(ssid) == 0)
    {
        Serial.println("[WIFI_DRIVER] Empty SSID provided, skipping connection.");
        return false;
    }

    Serial.printf("\n[WIFI_DRIVER] Connecting to SSID: %s\n", ssid);
    Serial.flush();

    // Preserve SoftAP mode if running concurrently
    if (WiFi.getMode() & WIFI_MODE_AP)
    {
        WiFi.mode(WIFI_AP_STA);
    }
    else
    {
        WiFi.mode(WIFI_STA);
    }

    WiFi.begin(ssid, password);

    int retries = 0;
    while (WiFi.status() != WL_CONNECTED && retries < WIFI_MAX_RETRIES)
    {
        if (APMode_app_isRunning())
        {
            Serial.println("\n[WIFI_DRIVER] AP Mode started, cancelling STA connection attempt.");
            WiFi.disconnect(false);
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(WIFI_RETRY_INTERVAL_MS));
        Serial.print(".");
        Serial.flush();
        retries++;
    }

    if (WiFi.status() == WL_CONNECTED)
    {
        Serial.println("\n[WIFI_DRIVER] Connected successfully!");
        Serial.printf("[WIFI_DRIVER] IP Address: %s | Signal (RSSI): %d dBm\n", 
                      WiFi.localIP().toString().c_str(), WiFi.RSSI());
        Serial.flush();
        return true;
    }
    else
    {
        Serial.println("\n[WIFI_DRIVER] Connection failed / timed out.");
        Serial.flush();
        return false;
    }
}

bool WiFi_isConnected()
{
    return (WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0));
}

String WiFi_getIP()
{
    if (WiFi_isConnected())
    {
        return WiFi.localIP().toString();
    }
    return "0.0.0.0";
}

