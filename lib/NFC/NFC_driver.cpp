#include "NFC_driver.h"
#include "I2CMutex.h"
#include <Wire.h>
#include <inttypes.h>

// PN532 normal frames over I2C. The task waits for ACK/RDY without holding the
// bus, so a missing card cannot lock out the keypad for a whole detection cycle.
enum class Phase : uint8_t { Idle, Ack, Response };
enum class IO : uint8_t { Busy, Good, Error };
enum class CommandResult : uint8_t { Pending, Complete, Error };
enum class ScanPhase : uint8_t { FieldOff, WaitOff, FieldOn, WaitOn, Detect };
static Phase s_phase = Phase::Idle;
static ScanPhase s_scanPhase = ScanPhase::FieldOff;
static uint32_t s_fieldChangedAt = 0;
static uint32_t s_started = 0;
static uint8_t s_frame[31] = {};
static bool s_initialized = false;

static IO writeBytes(const uint8_t* data, size_t count)
{
    if (!I2C_lockBackground()) return IO::Busy;
    Wire.beginTransmission(static_cast<uint8_t>(NFC_PN532_I2C_ADDR));
    size_t written = Wire.write(data, count);
    uint8_t error = Wire.endTransmission();
    I2C_unlock();
    return error == 0 && written == count ? IO::Good : IO::Error;
}

static IO readBytes(uint8_t* data, uint8_t count)
{
    if (!I2C_lockBackground()) return IO::Busy;
    uint8_t received = Wire.requestFrom(static_cast<uint8_t>(NFC_PN532_I2C_ADDR), count);
    for (uint8_t i = 0; i < received; ++i) data[i] = Wire.read();
    I2C_unlock();
    return received == count ? IO::Good : IO::Error;
}

static CommandResult commandStep(const uint8_t* command, uint8_t length)
{
    if (s_phase == Phase::Idle) {
        uint8_t packet[24] = {0, 0, 0xFF};
        if (!length || length + 8 > sizeof(packet)) return CommandResult::Error;
        packet[3] = length + 1;
        packet[4] = static_cast<uint8_t>(-packet[3]);
        packet[5] = 0xD4;
        uint8_t sum = 0xD4;
        for (uint8_t i = 0; i < length; ++i) { packet[6 + i] = command[i]; sum += command[i]; }
        packet[6 + length] = static_cast<uint8_t>(-sum);
        packet[7 + length] = 0;
        IO sent = writeBytes(packet, length + 8);
        if (sent == IO::Busy) return CommandResult::Pending;
        if (sent == IO::Error) return CommandResult::Error;
        s_started = millis();
        s_phase = Phase::Ack;
        return CommandResult::Pending;
    }
    if (millis() - s_started >= NFC_COMMAND_TIMEOUT_MS) {
        s_phase = Phase::Idle;
        return CommandResult::Error;
    }
    uint8_t ready = 0;
    IO status = readBytes(&ready, 1);
    if (status == IO::Busy) return CommandResult::Pending;
    if (status == IO::Error) { s_phase = Phase::Idle; return CommandResult::Error; }
    if (ready != 1) return CommandResult::Pending;
    if (s_phase == Phase::Ack) {
        uint8_t ack[7] = {};
        IO received = readBytes(ack, sizeof(ack));
        if (received == IO::Busy) return CommandResult::Pending;
        static const uint8_t expected[] = {1, 0, 0, 0xFF, 0, 0xFF, 0};
        if (received == IO::Error || memcmp(ack, expected, sizeof(expected))) {
            s_phase = Phase::Idle; return CommandResult::Error;
        }
        s_phase = Phase::Response;
        return CommandResult::Pending;
    }
    uint8_t response[32] = {};
    IO received = readBytes(response, sizeof(response));
    if (received == IO::Busy) return CommandResult::Pending;
    s_phase = Phase::Idle;
    if (received == IO::Error || response[0] != 1) return CommandResult::Error;
    memcpy(s_frame, response + 1, sizeof(s_frame));
    uint8_t payloadLength = s_frame[3];
    if (s_frame[0] || s_frame[1] || s_frame[2] != 0xFF ||
        static_cast<uint8_t>(payloadLength + s_frame[4]) != 0 || payloadLength < 2 ||
        payloadLength + 7 > sizeof(s_frame) || s_frame[5] != 0xD5 ||
        s_frame[6] != static_cast<uint8_t>(command[0] + 1) || s_frame[payloadLength + 6] != 0)
        return CommandResult::Error;
    uint8_t sum = 0;
    for (uint8_t i = 5; i <= payloadLength + 5; ++i) sum += s_frame[i];
    return sum == 0 ? CommandResult::Complete : CommandResult::Error;
}

static bool configure(const uint8_t* command, uint8_t length)
{
    uint32_t started = millis();
    s_phase = Phase::Idle;
    do {
        CommandResult result = commandStep(command, length);
        if (result == CommandResult::Complete) return true;
        if (result == CommandResult::Error) return false;
        vTaskDelay(pdMS_TO_TICKS(NFC_DRIVER_POLL_MS)); // No bus lock is held here.
    } while (millis() - started < 600);
    s_phase = Phase::Idle;
    return false;
}

// =========================================================================
// PN532 Driver Initialization, Non-Blocking UID Polling & Formatting
// =========================================================================

bool NFC_init()
{
    s_initialized = false;
    s_phase = Phase::Idle;
    s_scanPhase = ScanPhase::FieldOff;
    // Host ACK also aborts a stale command after a timeout or device reset.
    static const uint8_t abort[] = {0, 0, 0xFF, 0, 0xFF, 0};
    writeBytes(abort, sizeof(abort));
    vTaskDelay(pdMS_TO_TICKS(10));
    static const uint8_t firmware[] = {0x02};
    static const uint8_t sam[] = {0x14, 0x01, 0x14, 0x00}; // Normal mode; no IRQ GPIO.
    static const uint8_t retries[] = {0x32, 0x05, 0xFF, 0x01, 0x00}; // One passive activation attempt.
    if (!configure(firmware, sizeof(firmware)) || s_frame[3] < 6 || s_frame[7] != 0x32) return false;
    if (!configure(sam, sizeof(sam)) || !configure(retries, sizeof(retries))) return false;
    s_initialized = true;
    Serial.println("[NFC] PN532 ready; short I2C transactions, no IRQ pin required.");
    return true;
}

NFCScanResult NFC_pollUID(uint8_t* uid, uint8_t* uidLen)
{
    if (!s_initialized || !uid || !uidLen) return NFCScanResult::Error;
    *uidLen = 0;
    // InListPassiveTarget leaves the detected card selected. A second REQA may
    // then get no reply from that same card. Start every check with a brief RF
    // reset so it discovers the card actually present, including a replacement.
    // These are reader stages, not card-removal events; never clear the cached
    // UID while the field is off or a command is pending.
    static const uint8_t fieldOff[] = {0x32, 0x01, 0x00};
    static const uint8_t fieldOn[] = {0x32, 0x01, 0x01};
    static const uint8_t detect[] = {0x4A, 0x01, 0x00};
    if (s_scanPhase == ScanPhase::WaitOff) {
        if (millis() - s_fieldChangedAt < NFC_RF_OFF_SETTLE_MS) return NFCScanResult::Pending;
        s_scanPhase = ScanPhase::FieldOn;
    } else if (s_scanPhase == ScanPhase::WaitOn) {
        if (millis() - s_fieldChangedAt < NFC_RF_ON_SETTLE_MS) return NFCScanResult::Pending;
        s_scanPhase = ScanPhase::Detect;
    }
    bool turningOff = s_scanPhase == ScanPhase::FieldOff;
    bool turningOn = s_scanPhase == ScanPhase::FieldOn;
    CommandResult result = turningOff ? commandStep(fieldOff, sizeof(fieldOff)) :
        turningOn ? commandStep(fieldOn, sizeof(fieldOn)) : commandStep(detect, sizeof(detect));
    if (result == CommandResult::Pending) return NFCScanResult::Pending;
    if (result == CommandResult::Error) {
        s_initialized = false;
        s_scanPhase = ScanPhase::FieldOff;
        return NFCScanResult::Error;
    }
    if (turningOff || turningOn) {
        s_fieldChangedAt = millis();
        s_scanPhase = turningOff ? ScanPhase::WaitOff : ScanPhase::WaitOn;
        return NFCScanResult::Pending;
    }
    s_scanPhase = ScanPhase::FieldOff;
    if (s_frame[3] < 3) return NFCScanResult::Error;
    if (s_frame[7] == 0) return NFCScanResult::Absent;
    if (s_frame[7] != 1 || s_frame[3] < 8) return NFCScanResult::Error;
    uint8_t length = s_frame[12];
    if ((length != 4 && length != 7) || s_frame[3] < 8 + length) return NFCScanResult::Error;
    memcpy(uid, s_frame + 13, length);
    *uidLen = length;
    return NFCScanResult::Present;
}

void NFC_uidToString(const uint8_t* uid, uint8_t uidLen, char* buf, size_t size)
{
    if (!buf || !size) return;
    buf[0] = 0;
    if (!uid || (uidLen != 4 && uidLen != 7)) return;
    // Match the original firmware's decimal convention: first byte least significant.
    // Raw E9:4B:6A:E7 -> 3882503145 (the opposite order yields 3914033895).
    // Use 64 bits so a seven-byte UID is preserved without truncation or overflow.
    uint64_t value = 0;
    for (uint8_t i = 0; i < uidLen; ++i) value |= static_cast<uint64_t>(uid[i]) << (8 * i);
    char decimal[21];
    int written = snprintf(decimal, sizeof(decimal), "%" PRIu64, value);
    // A partial ID must never identify/authenticate another card.
    if (written <= 0 || static_cast<size_t>(written) >= size) return;
    memcpy(buf, decimal, static_cast<size_t>(written) + 1);
}
