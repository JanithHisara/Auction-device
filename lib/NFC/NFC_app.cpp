#include "NFC_app.h"

// =========================================================================
// PN532 NFC Reader Task & Thread-Safe Card Presence Cache
// =========================================================================

TaskHandle_t NFCAppHandle = NULL;
QueueHandle_t NFCQueue = NULL;
static NFCPresence s_presence = {};
static bool s_changed = false;
static portMUX_TYPE s_nfcMux = portMUX_INITIALIZER_UNLOCKED;

void NFC_app_getPresence(NFCPresence* out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_nfcMux);
    *out = s_presence;
    portEXIT_CRITICAL(&s_nfcMux);
    // A blocked/broken reader must not leave a remembered UID authorized forever.
    if (out->present && millis() - out->lastSeenMs > NFC_PRESENCE_MAX_AGE_MS) out->present = false;
    if (!out->present) out->uid[0] = 0;
}

bool NFC_app_cardMatches(const char* uid, uint32_t generation)
{
    NFCPresence current;
    NFC_app_getPresence(&current);
    return uid && current.present && current.generation == generation && !strcmp(uid, current.uid);
}

bool NFC_app_hasNewCard()
{
    portENTER_CRITICAL(&s_nfcMux);
    bool changed = s_changed;
    s_changed = false;
    portEXIT_CRITICAL(&s_nfcMux);
    return changed;
}

static bool observeCard(const char* uid, bool present)
{
    NFCEvent event = {};
    portENTER_CRITICAL(&s_nfcMux);
    bool expired = s_presence.present && millis() - s_presence.lastSeenMs > NFC_PRESENCE_MAX_AGE_MS;
    bool changed = s_presence.present != present || (present && (expired || strcmp(s_presence.uid, uid)));
    if (changed) {
        ++s_presence.generation;
        if (!s_presence.generation) ++s_presence.generation;
        s_changed = true;
    }
    s_presence.present = present;
    strlcpy(s_presence.uid, present ? uid : "", sizeof(s_presence.uid));
    if (present) s_presence.lastSeenMs = millis();
    strlcpy(event.uid, s_presence.uid, sizeof(event.uid));
    event.present = present;
    event.generation = s_presence.generation;
    portEXIT_CRITICAL(&s_nfcMux);
    if (changed && event.present) Serial.printf("[NFC] Card UID (decimal): %s\n", event.uid);
    if (changed && NFCQueue) xQueueOverwrite(NFCQueue, &event);
    return changed;
}

void NFC_app(void* pvParameters)
{
    NFCQueue = xQueueCreate(1, sizeof(NFCEvent));
    if (!NFCQueue) { Serial.println("[NFC] Cannot allocate presence queue."); vTaskDelete(NULL); return; }
    bool ready = false;
    bool scanning = false;
    uint32_t nextScanAt = 0, retryAt = 0;
    while (true) {
        uint32_t now = millis();
        // Publish a prolonged reader failure once, rather than treating every
        // busy bus, timeout or malformed frame as a physical card removal.
        NFCPresence current;
        NFC_app_getPresence(&current);
        if (!current.present) observeCard("", false);
        if (!ready) {
            if (!retryAt || static_cast<int32_t>(now - retryAt) >= 0) {
                ready = NFC_init();
                if (!ready) {
                    retryAt = millis() + NFC_INIT_RETRY_DELAY_MS;
                } else retryAt = 0; // Keep the 750 ms schedule across reader recovery.
            }
        } else if (scanning || !nextScanAt || static_cast<int32_t>(now - nextScanAt) >= 0) {
            if (!scanning) nextScanAt = now + NFC_SCAN_INTERVAL_MS;
            uint8_t uid[7] = {}, length = 0;
            NFCScanResult result = NFC_pollUID(uid, &length);
            scanning = result == NFCScanResult::Pending;
            if (result == NFCScanResult::Present) {
                char value[32];
                NFC_uidToString(uid, length, value, sizeof(value));
                if (observeCard(value, true)) {
                    char raw[21] = {};
                    for (uint8_t i = 0; i < length; ++i)
                        snprintf(raw + i * 3, sizeof(raw) - i * 3, i + 1 < length ? "%02X:" : "%02X", uid[i]);
                    Serial.printf("[NFC] Raw UID (%u bytes): %s\n", static_cast<unsigned>(length), raw);
                }
            } else if (result == NFCScanResult::Absent) observeCard("", false);
            else if (result == NFCScanResult::Error) {
                Serial.println("[NFC] Reader check failed; recovering, not a confirmed removal.");
                ready = false;
                scanning = false;
                retryAt = millis() + NFC_RECOVERY_DELAY_MS;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(NFC_DRIVER_POLL_MS));
    }
}
