#ifndef OTA_HAL_H
#define OTA_HAL_H

#include <Arduino.h>

// =========================================================================
// GitHub OTA Firmware Update Configuration
// =========================================================================

// Current firmware version compiled into this binary (Semantic Versioning:
// MAJOR.MINOR.PATCH)
#define FIRMWARE_VERSION "1.0.0"

// GitHub raw version manifest URL (JSON with
// {"version":"1.0.1","url":"https://.../firmware.bin"}) Replace <OWNER>/<REPO>
// with your GitHub username/organization and repository name.
#define OTA_VERSION_URL "https://raw.githubusercontent.com/Incbotic/AuctionBin/main/version.json"

// Optional GitHub Personal Access Token for private repositories (leave empty
// "" for public repos)
#define OTA_GITHUB_TOKEN ""

// NVS storage namespace and keys for OTA state
#define OTA_PREF_NAMESPACE "ota-config"
#define OTA_PREF_KEY_PENDING "ota_pending"
#define OTA_PREF_KEY_VERSION "ota_version"

// Networking & Flash Streaming Tunables
#define OTA_WIFI_WAIT_TIMEOUT_MS 30000
#define OTA_HTTP_TIMEOUT_MS 15000
#define OTA_CHUNK_SIZE 1024

#endif // OTA_HAL_H
