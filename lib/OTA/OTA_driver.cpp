#include "OTA_driver.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <memory>
#include <new>
#include <stdlib.h>
#include <string.h>

// =========================================================================
// Persistent 0 / 1 Update Flag (NVS)
// =========================================================================

bool OTA_isPending() {
  Preferences prefs;
  if (!prefs.begin(OTA_PREF_NAMESPACE, true)) {
    return false;
  }
  uint8_t val = prefs.getUChar(OTA_PREF_KEY_PENDING, 0);
  prefs.end();
  return val == 1;
}

void OTA_setPending(bool pending) {
  Preferences prefs;
  if (!prefs.begin(OTA_PREF_NAMESPACE, false)) {
    Serial.println("[OTA_DRV] Failed to open NVS namespace.");
    return;
  }
  prefs.putUChar(OTA_PREF_KEY_PENDING, pending ? 1 : 0);
  prefs.end();
  Serial.printf("[OTA_DRV] ota_pending set to %d\n", pending ? 1 : 0);
}

void OTA_getCurrentVersion(char *out, size_t len) {
  if (!out || len == 0)
    return;
  strlcpy(out, FIRMWARE_VERSION, len);

  Preferences prefs;
  if (!prefs.begin(OTA_PREF_NAMESPACE, true)) {
    return;
  }
  String saved = prefs.getString(OTA_PREF_KEY_VERSION, "");
  prefs.end();

  if (saved.length() > 0) {
    const char *v = saved.c_str();
    if (v[0] == 'v' || v[0] == 'V')
      v++;
    if (OTA_isNewerVersion(v, FIRMWARE_VERSION)) {
      strlcpy(out, v, len);
    }
  }
}

void OTA_setInstalledVersion(const char *version) {
  if (!version || !version[0])
    return;
  if (version[0] == 'v' || version[0] == 'V')
    version++;

  Preferences prefs;
  if (!prefs.begin(OTA_PREF_NAMESPACE, false)) {
    Serial.println("[OTA_DRV] Failed to open NVS to save version.");
    return;
  }
  prefs.putString(OTA_PREF_KEY_VERSION, version);
  prefs.end();
  Serial.printf("[OTA_DRV] Saved installed version to NVS: %s\n", version);
}

// =========================================================================
// Semantic Version Comparison (e.g. "1.0.2" vs "1.0.0" or "v1.0.2")
// =========================================================================

static void parseVersion(const char *ver, int outParts[3]) {
  outParts[0] = outParts[1] = outParts[2] = 0;
  if (!ver)
    return;
  if (ver[0] == 'v' || ver[0] == 'V')
    ver++;

  char buf[32];
  strlcpy(buf, ver, sizeof(buf));
  char *ptr = buf;
  for (int i = 0; i < 3 && ptr && *ptr; ++i) {
    char *dot = strchr(ptr, '.');
    if (dot)
      *dot = '\0';
    outParts[i] = atoi(ptr);
    ptr = dot ? (dot + 1) : nullptr;
  }
}

bool OTA_isNewerVersion(const char *remoteVersion, const char *currentVersion) {
  int remote[3] = {0, 0, 0};
  int current[3] = {0, 0, 0};
  parseVersion(remoteVersion, remote);
  parseVersion(currentVersion, current);

  for (int i = 0; i < 3; ++i) {
    if (remote[i] > current[i])
      return true;
    if (remote[i] < current[i])
      return false;
  }
  return false;
}

// =========================================================================
// Internal Helper: Report Progress Safely
// =========================================================================

static void emitProgress(OTAProgressCallback cb, OTAState state, uint8_t pct,
                         const char *status, const char *detail) {
  if (!cb)
    return;
  OTAProgress p = {};
  p.state = state;
  p.percent = pct > 100 ? 100 : pct;
  strlcpy(p.statusText, status ? status : "", sizeof(p.statusText));
  strlcpy(p.detailText, detail ? detail : "", sizeof(p.detailText));
  cb(p);
}

static void applyGitHubHeaders(HTTPClient &http) {
  http.setTimeout(OTA_HTTP_TIMEOUT_MS);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (strlen(OTA_GITHUB_TOKEN) > 0) {
    http.addHeader("Authorization", String("token ") + OTA_GITHUB_TOKEN);
  }
}

// =========================================================================
// GitHub Check, Download & Flash Installation
// =========================================================================

bool OTA_runUpdate(OTAProgressCallback onProgress) {
  char currentVersion[32] = {0};
  OTA_getCurrentVersion(currentVersion, sizeof(currentVersion));
  char curDetail[48];
  snprintf(curDetail, sizeof(curDetail), "Current: v%s", currentVersion);
  emitProgress(onProgress, OTAState::Checking, 0, "Checking for updates...",
               curDetail);

  if (strstr(OTA_VERSION_URL, "<OWNER>") != nullptr ||
      strstr(OTA_VERSION_URL, "<REPO>") != nullptr) {
    Serial.println("[OTA_DRV] GitHub URL not configured in OTA_hal.h.");
    OTA_setPending(false);
    emitProgress(onProgress, OTAState::Error, 0, "Update URL not set",
                 "Configure GitHub repo in OTA_hal.h");
    return false;
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[OTA_DRV] Wi-Fi not connected.");
    OTA_setPending(false);
    emitProgress(onProgress, OTAState::Error, 0, "Wi-Fi not connected",
                 "Returning to normal start...");
    return false;
  }

  // Step 1: Fetch version manifest from GitHub
  char remoteVersion[32] = {0};
  char firmwareUrl[256] = {0};
  {
    WiFiClientSecure client;
    client.setInsecure(); // GitHub uses standard HTTPS; avoid pinned root CA
                          // expiry
    HTTPClient http;

    Serial.printf("[OTA_DRV] Checking manifest: %s\n", OTA_VERSION_URL);
    if (!http.begin(client, OTA_VERSION_URL)) {
      OTA_setPending(false);
      emitProgress(onProgress, OTAState::Error, 0, "Check failed",
                   "Unable to reach GitHub");
      return false;
    }
    applyGitHubHeaders(http);

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
      Serial.printf("[OTA_DRV] Manifest HTTP error: %d\n", code);
      http.end();
      OTA_setPending(false);
      char errDetail[48];
      snprintf(errDetail, sizeof(errDetail), "GitHub HTTP %d", code);
      emitProgress(onProgress, OTAState::Error, 0, "Update check failed",
                   errDetail);
      return false;
    }

    char manifestBuf[512] = {0};
    int manifestTotal = http.getSize();
    WiFiClient *manifestStream = http.getStreamPtr();
    int manifestLen = 0;
    unsigned long mStart = millis();
    while ((http.connected() || manifestStream->available() > 0) &&
           manifestLen < static_cast<int>(sizeof(manifestBuf) - 1) &&
           (manifestTotal < 0 || manifestLen < manifestTotal)) {
      if (manifestStream->available() > 0) {
        int r = manifestStream->readBytes(
            reinterpret_cast<uint8_t *>(manifestBuf + manifestLen),
            sizeof(manifestBuf) - 1 - manifestLen);
        if (r > 0) {
          manifestLen += r;
          mStart = millis();
        }
      } else {
        if (millis() - mStart > OTA_HTTP_TIMEOUT_MS)
          break;
        vTaskDelay(pdMS_TO_TICKS(5));
      }
    }
    manifestBuf[manifestLen] = '\0';
    http.end();

    StaticJsonDocument<512> doc;
    DeserializationError jsonErr = deserializeJson(doc, manifestBuf);
    if (jsonErr) {
      Serial.printf("[OTA_DRV] JSON parse error: %s\n", jsonErr.c_str());
      OTA_setPending(false);
      emitProgress(onProgress, OTAState::Error, 0, "Invalid version file",
                   "Check version.json format");
      return false;
    }

    // Support both custom version.json ({"version","url"}) and GitHub Releases
    // API
    const char *ver = doc["version"] | (doc["tag_name"] | "");
    const char *url = doc["url"] | "";
    if (!url[0] && doc["assets"].is<JsonArray>() && doc["assets"].size() > 0) {
      url = doc["assets"][0]["browser_download_url"] | "";
    }

    strlcpy(remoteVersion, ver, sizeof(remoteVersion));
    strlcpy(firmwareUrl, url, sizeof(firmwareUrl));
  }

  // Always clear pending flag (1 -> 0) after checking GitHub, before download
  // or normal start
  OTA_setPending(false);

  if (!remoteVersion[0] || !firmwareUrl[0]) {
    Serial.println("[OTA_DRV] Missing version or binary URL in manifest.");
    emitProgress(onProgress, OTAState::Error, 0, "Invalid manifest",
                 "Missing version or .bin URL");
    return false;
  }

  Serial.printf("[OTA_DRV] Current: %s | Remote: %s\n", currentVersion,
                remoteVersion);

  if (!OTA_isNewerVersion(remoteVersion, currentVersion)) {
    Serial.println("[OTA_DRV] Firmware is already up to date.");
    snprintf(curDetail, sizeof(curDetail), "Version: v%s", currentVersion);
    emitProgress(onProgress, OTAState::UpToDate, 100, "Already up to date!",
                 curDetail);
    return true;
  }

  // Step 2: Download and flash .bin into inactive OTA partition
  char verLabel[64];
  snprintf(verLabel, sizeof(verLabel), "New: v%s -> Installing...",
           remoteVersion);
  emitProgress(onProgress, OTAState::Downloading, 0, "Downloading update...",
               verLabel);

  // Reserve the 4 KB SPI flash buffer and 1 KB chunk buffer BEFORE opening the TLS socket,
  // while contiguous free heap is high (~90-100 KB).
  Serial.printf("[OTA_DRV] Pre-TLS Heap: %u | Max block: %u\n",
                ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
    Serial.printf("[OTA_DRV] Update.begin failed: %s\n", Update.errorString());
    emitProgress(onProgress, OTAState::Error, 0, "Flash init failed",
                 Update.errorString());
    return false;
  }

  std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[OTA_CHUNK_SIZE]);
  if (!buffer) {
    Serial.println("[OTA_DRV] Out of heap allocating OTA buffer.");
    Update.abort();
    emitProgress(onProgress, OTAState::Error, 0, "Out of memory",
                 "Retry update");
    return false;
  }

  WiFiClientSecure dlClient;
  dlClient.setInsecure();
  HTTPClient dlHttp;

  Serial.printf("[OTA_DRV] Downloading binary: %s\n", firmwareUrl);
  if (!dlHttp.begin(dlClient, firmwareUrl)) {
    Update.abort();
    emitProgress(onProgress, OTAState::Error, 0, "Download failed",
                 "Cannot open firmware URL");
    return false;
  }
  applyGitHubHeaders(dlHttp);

  int dlCode = dlHttp.GET();
  if (dlCode != HTTP_CODE_OK) {
    char tlsErr[96] = {0};
    dlClient.lastError(tlsErr, sizeof(tlsErr));
    Serial.printf("[OTA_DRV] Binary HTTP error: %d (%s) | TLS: %s | Heap: %u | Max block: %u\n",
                  dlCode, HTTPClient::errorToString(dlCode).c_str(), tlsErr,
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    Update.abort();
    dlHttp.end();
    char errDetail[48];
    snprintf(errDetail, sizeof(errDetail), "Download HTTP %d", dlCode);
    emitProgress(onProgress, OTAState::Error, 0, "Download failed", errDetail);
    return false;
  }

  int totalLength = dlHttp.getSize();
  Serial.printf("[OTA_DRV] Binary size: %d bytes | Heap: %u | Stack HWM: %u\n",
                totalLength, ESP.getFreeHeap(),
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(NULL)));

  WiFiClient *stream = dlHttp.getStreamPtr();
  size_t written = 0;
  uint8_t lastPct = 255;
  unsigned long lastDataAt = millis();

  while ((dlHttp.connected() || stream->available() > 0) &&
         (totalLength < 0 || written < static_cast<size_t>(totalLength))) {
    size_t avail = stream->available();
    if (avail > 0) {
      size_t toRead = avail > OTA_CHUNK_SIZE ? OTA_CHUNK_SIZE : avail;
      int bytesRead = stream->readBytes(buffer.get(), toRead);
      if (bytesRead > 0) {
        if (Update.write(buffer.get(), static_cast<size_t>(bytesRead)) !=
            static_cast<size_t>(bytesRead)) {
          Serial.printf("[OTA_DRV] Update.write failed: %s\n",
                        Update.errorString());
          Update.abort();
          dlHttp.end();
          emitProgress(onProgress, OTAState::Error,
                       lastPct == 255 ? 0 : lastPct, "Install error",
                       Update.errorString());
          return false;
        }
        written += static_cast<size_t>(bytesRead);
        lastDataAt = millis();

        uint8_t pct =
            (totalLength > 0)
                ? static_cast<uint8_t>((written * 100ULL) /
                                       static_cast<size_t>(totalLength))
                : 50;
        if (pct > 100)
          pct = 100;

        if (pct != lastPct) {
          lastPct = pct;
          char status[64];
          char detail[96];
          snprintf(status, sizeof(status),
                   pct < 90 ? "Downloading update..." : "Installing update...");
          snprintf(detail, sizeof(detail), "v%s  (%u%%)", remoteVersion, pct);
          emitProgress(onProgress,
                       pct < 90 ? OTAState::Downloading : OTAState::Installing,
                       pct, status, detail);
        }
      }
    } else {
      if (millis() - lastDataAt > OTA_HTTP_TIMEOUT_MS) {
        Serial.println("[OTA_DRV] Download stream timed out.");
        Update.abort();
        dlHttp.end();
        emitProgress(onProgress, OTAState::Error, lastPct == 255 ? 0 : lastPct,
                     "Download timeout", "Check Wi-Fi connection");
        return false;
      }
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    vTaskDelay(pdMS_TO_TICKS(1));
  }

  dlHttp.end();

  if (totalLength > 0 && written != static_cast<size_t>(totalLength)) {
    Serial.printf("[OTA_DRV] Incomplete download: %u / %d bytes\n",
                  static_cast<unsigned>(written), totalLength);
    Update.abort();
    emitProgress(onProgress, OTAState::Error, lastPct == 255 ? 0 : lastPct,
                 "Download incomplete", "Connection closed early");
    return false;
  }

  emitProgress(onProgress, OTAState::Installing, 100, "Finalizing install...",
               "Verifying firmware...");

  if (!Update.end(true) || !Update.isFinished()) {
    Serial.printf("[OTA_DRV] Update.end failed: %s\n", Update.errorString());
    emitProgress(onProgress, OTAState::Error, 100, "Install failed",
                 Update.errorString());
    return false;
  }

  OTA_setInstalledVersion(remoteVersion);
  Serial.println(
      "[OTA_DRV] Firmware update installed successfully! Restarting...");
  char doneDetail[48];
  snprintf(doneDetail, sizeof(doneDetail), "Updated to v%s. Restarting...",
           remoteVersion[0] == 'v' || remoteVersion[0] == 'V'
               ? remoteVersion + 1
               : remoteVersion);
  emitProgress(onProgress, OTAState::Success, 100, "Update complete!",
               doneDetail);
  return true;
}
