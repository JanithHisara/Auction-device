#ifndef NFC_APP_H
#define NFC_APP_H

#include <Arduino.h>
#include "NFC_driver.h"

// =========================================================================
// NFC presence event — posted on insertion, removal, or UID changes.
// =========================================================================

struct NFCEvent {
    char uid[32];   // Unsigned decimal UID string, e.g. "3882503145".
    bool present;
    uint32_t generation;
};

struct NFCPresence {
    char uid[32];
    bool present;
    uint32_t generation; // Changes on removal or UID changes, not on heartbeats.
    uint32_t lastSeenMs;
};
void NFC_app_getPresence(NFCPresence* out);
bool NFC_app_cardMatches(const char* uid, uint32_t generation);

// =========================================================================
// FreeRTOS Task & Queue Handles
// =========================================================================

extern TaskHandle_t  NFCAppHandle;
extern QueueHandle_t NFCQueue;

// =========================================================================
// Application Function Declarations
// =========================================================================

void NFC_app(void *pvParameters);

// Returns true once per presence/UID change (clears internal flag on read).
bool NFC_app_hasNewCard();

#endif // NFC_APP_H
