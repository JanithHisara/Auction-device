#ifndef NFC_DRIVER_H
#define NFC_DRIVER_H

#include <Arduino.h>
#include "NFC_hal.h"

// =========================================================================
// Driver Function Declarations
// =========================================================================

// Initialize PN532 normal mode and bounded passive retries using short transactions.
bool NFC_init();
enum class NFCScanResult : uint8_t { Pending, Present, Absent, Error };
// Each scan stages RF off/settle/on/settle/detection. Only a completed, valid
// response with zero targets is Absent; pending IO and reader faults are distinct.
NFCScanResult NFC_pollUID(uint8_t* uid, uint8_t* uidLen);

// Format a four/seven-byte UID as an unsigned decimal number, LSB first.
// Raw E9:4B:6A:E7 becomes "3882503145". Allow 18 bytes for any supported UID.
// Invalid input or insufficient space produces an empty string, never a partial ID.
void NFC_uidToString(const uint8_t* uid, uint8_t uidLen, char* buf, size_t bufSize);

#endif // NFC_DRIVER_H
