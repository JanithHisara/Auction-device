#include "APMode_driver.h"
#include "APMode_hal.h"

#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <ArduinoJson.h>

// ─── Module-private state ──────────────────────────────────────────────────────
static DNSServer  dnsServer;
static WebServer  server(AP_HTTP_PORT);
static bool       apActive = false;
static String     apIPCache;

// ─── Forward declarations for route handlers ───────────────────────────────────
static void handleRoot();
static void handleScan();
static void handleSave();
static void handleNotFound();
static void serveStaticFile(const String& path, const String& mimeType);

// ─── Helpers ───────────────────────────────────────────────────────────────────
static void serveStaticFile(const String& path, const String& mimeType)
{
    if (!LittleFS.exists(path))
    {
        server.send(404, "text/plain", "File Not Found: " + path);
        return;
    }
    File file = LittleFS.open(path, "r");
    server.streamFile(file, mimeType);
    file.close();
}

// ─── Route handlers ────────────────────────────────────────────────────────────
static void handleRoot()
{
    serveStaticFile("/index.html", "text/html");
}

static void handleScan()
{
    int n = WiFi.scanNetworks();
    StaticJsonDocument<2048> doc;
    JsonArray arr = doc.to<JsonArray>();

    for (int i = 0; i < n; i++)
    {
        JsonObject net  = arr.createNestedObject();
        net["ssid"]     = WiFi.SSID(i);
        net["rssi"]     = WiFi.RSSI(i);
    }

    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

static void handleSave()
{
    if (!server.hasArg("plain"))
    {
        server.send(400, "text/plain", "Missing body");
        return;
    }

    String body = server.arg("plain");
    StaticJsonDocument<256> doc;
    DeserializationError err = deserializeJson(doc, body);

    if (err)
    {
        server.send(400, "text/plain", "Invalid JSON");
        return;
    }

    const char* ssid     = doc[PREF_KEY_SSID]      | "";
    const char* pass     = doc[PREF_KEY_PASS]       | "";
    const char* deviceId = doc[PREF_KEY_DEVICE_ID]  | "";

    Preferences prefs;
    prefs.begin(PREF_NAMESPACE, false);
    prefs.putString(PREF_KEY_SSID,      ssid);
    prefs.putString(PREF_KEY_PASS,      pass);
    prefs.putString(PREF_KEY_DEVICE_ID, deviceId);
    prefs.end();

    server.send(200, "text/plain", "Saved. Restarting...");
    delay(500);
    ESP.restart();
}

static void handleNotFound()
{
    // Captive-portal redirect — send all unknown requests back to root
    server.sendHeader("Location", String("http://") + AP_IP + "/", true);
    server.send(302, "text/plain", "");
}

// ─── Public driver API ─────────────────────────────────────────────────────────
bool APMode_start()
{
    if (apActive) return true;

    // Mount filesystem
    if (!LittleFS.begin(true))
    {
        Serial.println("[APMODE_DRV] LittleFS mount failed.");
        return false;
    }

    // 1. Stop background STA connection attempts that cause channel-hopping RF starvation
    WiFi.disconnect(false);
    vTaskDelay(pdMS_TO_TICKS(50));

    // 2. Set AP+STA mode (allows SoftAP while still supporting WiFi.scanNetworks() for setup UI)
    WiFi.mode(WIFI_AP_STA);

    // 3. Disable modem sleep so the radio stays awake 100% of the time (prevents dropped beacons)
    WiFi.setSleep(false);

    // 4. Configure fixed IP and DHCP server explicitly
    IPAddress apIP(192, 168, 4, 1);
    IPAddress gateway(192, 168, 4, 1);
    IPAddress subnet(255, 255, 255, 0);
    WiFi.softAPConfig(apIP, gateway, subnet);

    // 5. Start SoftAP on Channel 1, broadcast SSID (hidden=0), max 4 clients
    if (!WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 4))
    {
        Serial.println("[APMODE_DRV] softAP failed to start.");
        return false;
    }

    // 6. Maximize radio transmit power for strongest beacon reach
    WiFi.setTxPower(WIFI_POWER_19_5dBm);

    apIPCache = WiFi.softAPIP().toString();
    Serial.printf("[APMODE_DRV] AP started — SSID: %s  IP: %s (Channel 1, Max Power)\n", AP_SSID, apIPCache.c_str());

    // DNS — catch-all for captive portal
    dnsServer.start(DNS_PORT, "*", apIP);

    // Register HTTP routes only once to avoid duplicate handlers on screen re-entry
    static bool routesConfigured = false;
    if (!routesConfigured)
    {
        server.on("/",       HTTP_GET,  handleRoot);
        server.on("/scan",   HTTP_GET,  handleScan);
        server.on("/save",   HTTP_POST, handleSave);
        server.onNotFound(handleNotFound);
        routesConfigured = true;
    }

    server.begin();
    Serial.printf("[APMODE_DRV] HTTP server started on port %d\n", AP_HTTP_PORT);

    apActive = true;
    return true;
}

void APMode_stop()
{
    if (!apActive) return;

    server.stop();
    dnsServer.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(true);
    apIPCache = "";
    apActive  = false;

    Serial.println("[APMODE_DRV] AP stopped.");
}

void APMode_handle()
{
    dnsServer.processNextRequest();
    server.handleClient();
}

const char* APMode_getAPIP()
{
    return apIPCache.c_str();
}

bool APMode_hasSavedConfig()
{
    Preferences prefs;
    prefs.begin(PREF_NAMESPACE, true);
    bool exists = prefs.isKey(PREF_KEY_SSID);
    prefs.end();
    return exists;
}

static void loadSavedValue(const char* key, char* buf, size_t len)
{
    Preferences prefs;
    prefs.begin(PREF_NAMESPACE, true);
    String val = prefs.getString(key, "");
    prefs.end();
    strncpy(buf, val.c_str(), len - 1);
    buf[len - 1] = '\0';
}

void APMode_loadSavedSSID(char* buf, size_t len)
{
    loadSavedValue(PREF_KEY_SSID, buf, len);
}

void APMode_loadSavedPass(char* buf, size_t len)
{
    loadSavedValue(PREF_KEY_PASS, buf, len);
}

void APMode_loadDeviceId(char* buf, size_t len)
{
    loadSavedValue(PREF_KEY_DEVICE_ID, buf, len);
}
