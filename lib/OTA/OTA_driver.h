#ifndef OTA_DRIVER_H
#define OTA_DRIVER_H

#include <Arduino.h>
#include "OTA_hal.h"

// =========================================================================
// OTA Progress & Status Types
// =========================================================================

enum class OTAState : uint8_t {
    Idle = 0,
    Checking,
    UpToDate,
    Downloading,
    Installing,
    Success,
    Error
};

struct OTAProgress {
    OTAState state;
    uint8_t percent;        // 0..100
    char statusText[64];
    char detailText[96];
};

typedef void (*OTAProgressCallback)(const OTAProgress& progress);

// =========================================================================
// Persistent NVS Flag & Update Driver Prototypes
// =========================================================================

bool OTA_isPending();
void OTA_setPending(bool pending);
void OTA_getCurrentVersion(char* out, size_t len);
void OTA_setInstalledVersion(const char* version);
bool OTA_isNewerVersion(const char* remoteVersion, const char* currentVersion);
bool OTA_runUpdate(OTAProgressCallback onProgress);

#endif // OTA_DRIVER_H
