// Native regression tests compile the portable message handling below directly.
#if !defined(AUCTION_API_NATIVE_TEST)
#include "AuctionAPI_driver.h"
#include <WiFi.h>
#include <time.h>
#include <atomic>
#include "esp_websocket_client.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_tls.h"
#include "esp_transport.h"
#include "mbedtls/x509.h"
#include "APMode_app.h"
#include "WiFi_app.h"
#else
#include <ArduinoJson.h>
#endif
#include <stddef.h>
#include <string.h>
#include <math.h>

namespace {

// The transport forwards the original JSON to the API worker after inspecting it.
// A mutable char* makes ArduinoJson use zero-copy parsing, which rewrites that
// buffer with decoded strings and NUL terminators. Always parse it as read-only.
inline DeserializationError AuctionAPI_decodeMessage(JsonDocument& document,
                                                    const char* payload,
                                                    size_t length) {
    return deserializeJson(document, payload, length);
}

// Inspect only routing fields in the WebSocket callback. The full auction/item
// response is parsed by the worker, never by a second heap-backed document here.
using AuctionAPIEnvelope = StaticJsonDocument<JSON_OBJECT_SIZE(6) + 384>;

inline DeserializationError AuctionAPI_decodeEnvelope(AuctionAPIEnvelope& document,
                                                     const char* payload,
                                                     size_t length) {
    StaticJsonDocument<JSON_OBJECT_SIZE(6)> filter;
    filter["version"] = true;
    filter["type"] = true;
    filter["requestId"] = true;
    filter["sequence"] = true;
    filter["list"] = true;
    filter["item"] = true;
    return deserializeJson(document, payload, length, DeserializationOption::Filter(filter));
}

// One in-flight request has one reply slot. The callback owns the receive slot;
// access to the reply slot is protected by the driver's mutex. Neither slot
// allocates or resizes memory while TLS and the display are active.
template <size_t Capacity>
class AuctionAPIMessageBuffer {
public:
    bool append(const char* bytes, int length, int offset, int total) {
        if (length < 0 || offset < 0 || total < 0 ||
            static_cast<size_t>(total) > Capacity || (!bytes && length)) return false;
        if (!offset) { received_ = 0; expected_ = static_cast<size_t>(total); }
        if (static_cast<size_t>(total) != expected_) return false;
        if (static_cast<size_t>(offset) != received_ ||
            static_cast<size_t>(length) > static_cast<size_t>(total) ||
            received_ > static_cast<size_t>(total) - static_cast<size_t>(length)) return false;
        if (length) memcpy(receive_ + received_, bytes, static_cast<size_t>(length));
        received_ += static_cast<size_t>(length);
        receive_[received_] = '\0';
        return true;
    }
    const char* incoming() const { return receive_; }
    size_t received() const { return received_; }
    void resetReceive() { received_ = 0; expected_ = 0; receive_[0] = '\0'; }
    bool stageReply() {
        if (replyLength_ || !received_ || received_ != expected_) return false;
        memcpy(reply_, receive_, received_ + 1);
        replyLength_ = received_;
        return true;
    }
    const char* reply() const { return reply_; }
    size_t replyLength() const { return replyLength_; }
    void clearReply() { replyLength_ = 0; reply_[0] = '\0'; }

private:
    char receive_[Capacity + 1] = {};
    char reply_[Capacity + 1] = {};
    size_t received_ = 0, replyLength_ = 0, expected_ = 0;
};

} // namespace

bool AuctionAPI_parseOwnBid(JsonObject data, const char* itemId, const char* userId, float* amount) {
    if (!amount) return false;
    *amount = 0;
    JsonObject bid = data["ownBid"];
    if (!itemId || !itemId[0] || !userId || !userId[0] || bid.isNull() ||
        strcmp(bid["itemId"] | "", itemId) || strcmp(bid["userId"] | "", userId) ||
        !bid["amount"].is<float>()) return false;
    float value = bid["amount"].as<float>();
    if (!isfinite(value) || value < 0) return false;
    *amount = value;
    return true;
}

#if !defined(AUCTION_API_NATIVE_TEST)

extern const uint8_t auctionRootCA[] asm("_binary_certificates_auction_root_ca_pem_start");
extern const uint8_t auctionRootCAEnd[] asm("_binary_certificates_auction_root_ca_pem_end");
static esp_websocket_client_handle_t s_client = nullptr;
static SemaphoreHandle_t s_mutex = nullptr;
static std::atomic<bool> s_ready(false), s_failed(false);
static std::atomic<uint32_t> s_generation(0), s_listSequence(0), s_itemSequence(0);
static AuctionAPIMessageBuffer<AUCTION_WS_MAX_MESSAGE> s_messages;
static uint32_t s_pending = 0, s_sentAt = 0, s_wireSequence = 0;
static char s_pendingAction[32] = {};
static uint32_t s_nextConnect = 0, s_connectStarted = 0, s_backoff = 1000;
static std::atomic<bool> s_attemptVerified(false);
static bool s_clockRetried = false, s_trustLoaded = false;
static std::atomic<bool> s_socketErrorReported(false);

// IDF 4.4's WebSocket events omit the transport's TLS error details. Observe the
// actual failed socket through the linker's wrap hook, without clearing its
// error state or opening a second connection with a different allocation state.
extern "C" int __real_esp_transport_connect(esp_transport_handle_t, const char*, int, int);
extern "C" int __wrap_esp_transport_connect(esp_transport_handle_t transport, const char* host,
                                           int port, int timeoutMs) {
    Serial.printf("[TRANSPORT] Connecting TCP to %s:%d (timeout: %d ms)...\n", host, port, timeoutMs);
    int result = __real_esp_transport_connect(transport, host, port, timeoutMs);
    Serial.printf("[TRANSPORT] Connect to %s:%d -> result=%d (errno=%d: %s)\n",
                  host, port, result, errno, strerror(errno));
    if (result < 0) {
        const esp_tls_last_error_t* error = esp_transport_get_error_handle(transport);
        if (error && (error->last_error || error->esp_tls_error_code || error->esp_tls_flags) &&
            !s_socketErrorReported.exchange(true)) {
            int code = error->esp_tls_error_code;
            Serial.printf("[WS][TLS] host=%s esp=%s mbedtls=-0x%04x flags=0x%08x heap=%u largest=%u stack=%u\n",
                          host, esp_err_to_name(error->last_error), code < 0 ? -code : code,
                          error->esp_tls_flags, ESP.getFreeHeap(),
                          (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                          (unsigned)uxTaskGetStackHighWaterMark(nullptr));
            if (error->esp_tls_flags) {
                char reason[256] = {};
                mbedtls_x509_crt_verify_info(reason, sizeof(reason), "[WS][TLS] ", error->esp_tls_flags);
                Serial.print(reason);
            }
        }
    }
    return result;
}

// =========================================================================
// WebSocket Event Callback (Runs in ESP-IDF WebSocket Task)
// =========================================================================

static void wsEvent(void*, esp_event_base_t, int32_t event, void* opaque) {
    auto* data = static_cast<esp_websocket_event_data_t*>(opaque);
    if (event == WEBSOCKET_EVENT_CONNECTED) {
        Serial.println("[WS] WebSocket connected successfully! Ready for commands.");
        s_attemptVerified = true;
        s_listSequence = 0; s_itemSequence = 0;
        ++s_generation; s_ready = true;
        return;
    }
    if (event == WEBSOCKET_EVENT_DISCONNECTED || event == WEBSOCKET_EVENT_ERROR || event == WEBSOCKET_EVENT_CLOSED) {
        Serial.printf("[WS] Connection event: %s\n", event == WEBSOCKET_EVENT_ERROR ? "error" :
            event == WEBSOCKET_EVENT_CLOSED ? "closed" : "disconnected");
        s_ready = false; s_failed = true; return;
    }
    if (event != WEBSOCKET_EVENT_DATA) return;
    Serial.printf("[WS] Received frame: opcode=%d len=%d total=%d offset=%d\n",
                  data->op_code, data->data_len, data->payload_len, data->payload_offset);
    if (data->data_ptr && data->data_len > 0) {
        size_t previewLen = min((size_t)data->data_len, (size_t)120);
        char preview[121] = {};
        memcpy(preview, data->data_ptr, previewLen);
        preview[previewLen] = '\0';
        Serial.printf("[WS] Data preview: %s\n", preview);
    }
    // Control frames are handled by esp_websocket_client, including ping/pong.
    if (data->op_code != 1 && data->op_code != 0) return;
    if (!s_messages.append(data->data_ptr, data->data_len, data->payload_offset, data->payload_len)) {
        Serial.printf("[WS] Invalid receive chunk: offset=%d expected=%u bytes=%d total=%d\n",
            data->payload_offset, (unsigned)s_messages.received(), data->data_len, data->payload_len);
        s_failed = true; return;
    }
    if (s_messages.received() != static_cast<size_t>(data->payload_len)) return;
    AuctionAPIEnvelope doc;
    auto decodeError = AuctionAPI_decodeEnvelope(doc, s_messages.incoming(), s_messages.received());
    if (decodeError) {
        Serial.printf("[WS] Envelope rejected: %s bytes=%u capacity=%u used=%u heap=%u largest=%u\n",
            decodeError.c_str(), (unsigned)s_messages.received(), (unsigned)doc.capacity(), (unsigned)doc.memoryUsage(),
            ESP.getFreeHeap(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        s_failed = true; return;
    }
    const char* type = doc["type"] | "";
    if (!strcmp(type, "hello")) {
        Serial.println("[WS] Server hello confirmed.");
    } else if (!strcmp(type, "changed") || !strcmp(type, "broadcast")) {
        uint32_t sequence = doc["sequence"] | 0U;
        if (!sequence) sequence = s_itemSequence + 1;
        if ((doc["list"] | false) || !strcmp(type, "broadcast")) s_listSequence = sequence;
        if ((doc["item"] | false) || !strcmp(type, "broadcast")) s_itemSequence = sequence;
    } else if (!strcmp(type, "response")) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (s_pending && (doc["requestId"] | 0U) == s_pending && !s_messages.replyLength()) {
            s_messages.stageReply();
        }
        xSemaphoreGive(s_mutex);
    } else if (!strcmp(type, "protocol_error")) {
        Serial.println("[WS] Server rejected the protocol message; check request version and format.");
        s_failed = true;
    }
}

// =========================================================================
// Transport Lifecycle & Auto-Reconnect Management
// =========================================================================

bool AuctionAPI_transportInit() {
    if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return false;
    bool isSecure = (strncmp(AUCTION_WS_URL, "wss://", 6) == 0);
    if (isSecure && !s_trustLoaded) {
        // Parse the entire PEM chain once, before networking/display tasks start.
        // The legacy WebSocket client then borrows this verified CA store instead
        // of loading certificates through its separate PEM/DER configuration path.
        esp_err_t error = esp_tls_set_global_ca_store(auctionRootCA, auctionRootCAEnd - auctionRootCA);
        if (error != ESP_OK) {
            Serial.printf("[TLS] Cannot load trusted certificates: %s\n", esp_err_to_name(error));
            esp_tls_free_global_ca_store();
            return false;
        }
        unsigned count = 0;
        for (const mbedtls_x509_crt* cert = esp_tls_get_global_ca_store(); cert; cert = cert->next)
            if (cert->raw.len) ++count;
        if (!count) { esp_tls_free_global_ca_store(); return false; }
        s_trustLoaded = true;
        Serial.printf("[TLS] Loaded %u trusted CA certificates. WebSocket I/O buffer: %u bytes.\n",
                      count, (unsigned)AUCTION_WS_IO_BUFFER);
    }
    return s_mutex != nullptr;
}

void AuctionAPI_transportMaintain() {
    if (!AuctionAPI_transportInit()) return;
    if (APMode_app_isRunning()) {
        if (s_client) {
            s_ready = false;
            esp_websocket_client_stop(s_client);
            esp_websocket_client_destroy(s_client);
            s_client = nullptr;
            s_failed = false;
        }
        return;
    }
    bool wifi = WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0);
    if (s_client && (!wifi || s_failed || (!s_ready && millis() - s_connectStarted > AUCTION_WS_CONNECT_TIMEOUT_MS))) {
        bool openingFailed = wifi && !s_attemptVerified;
        s_ready = false;
        esp_websocket_client_stop(s_client);
        esp_websocket_client_destroy(s_client);
        s_client = nullptr; s_failed = false;
        s_nextConnect = millis() + s_backoff + esp_random() % 500;
        s_backoff = min(s_backoff * 2, (uint32_t)AUCTION_WS_RECONNECT_MAX_MS);
        if (openingFailed) {
            // Recover a stale/wrong clock once per failed connection sequence.
            if (!s_clockRetried) {
                s_clockRetried = true;
                WiFi_app_requestTimeSync();
            }
        }
    }
    if (s_ready) {
        s_backoff = 1000; s_clockRetried = false;
        return;
    }
    bool isSecure = (strncmp(AUCTION_WS_URL, "wss://", 6) == 0);
    // Secure connection needs time sync for certificate validation; plain ws:// connects immediately
    if (s_client || !wifi || (isSecure && !WiFi_app_isTimeSynchronized()) || static_cast<int32_t>(millis() - s_nextConnect) < 0) return;
    esp_websocket_client_config_t config = {};
    config.host = AUCTION_SERVER_HOST;
    config.port = AUCTION_SERVER_PORT;
    config.path = "/api/ws";
    config.transport = isSecure ? WEBSOCKET_TRANSPORT_OVER_SSL : WEBSOCKET_TRANSPORT_OVER_TCP;
    if (isSecure) {
        config.use_global_ca_store = true;
        config.skip_cert_common_name_check = false;
    }
    config.disable_auto_reconnect = true;
    config.buffer_size = AUCTION_WS_IO_BUFFER;
    config.task_stack = 8192;
    config.ping_interval_sec = AUCTION_WS_HEARTBEAT_SECONDS;
    config.pingpong_timeout_sec = 10;
    config.keep_alive_enable = true;
    s_connectStarted = millis(); s_messages.resetReceive(); s_failed = false; s_attemptVerified = false;
    s_socketErrorReported = false;
    Serial.printf("[WS] Initializing connection to %s:%d/api/ws (%s)...\n",
                  AUCTION_SERVER_HOST, AUCTION_SERVER_PORT, isSecure ? "SSL/WSS" : "TCP/WS");
    s_client = esp_websocket_client_init(&config);
    if (!s_client) { s_nextConnect = millis() + 5000; return; }
    esp_websocket_register_events(s_client, WEBSOCKET_EVENT_ANY, wsEvent, nullptr);
    if (esp_websocket_client_start(s_client) != ESP_OK) s_failed = true;
}

bool AuctionAPI_isWSConnected() { return s_ready && !s_failed && WiFi.status() == WL_CONNECTED; }
uint32_t AuctionAPI_connectionGeneration() { return s_generation; }
void AuctionAPI_restartTransport() { s_ready = false; s_failed = true; }
void AuctionAPI_eventSequences(uint32_t* list, uint32_t* item) { *list = s_listSequence; *item = s_itemSequence; }
const char* AuctionAPI_transportStatus() {
    if (WiFi.status() != WL_CONNECTED) return "Waiting for Wi-Fi";
    bool isSecure = (strncmp(AUCTION_WS_URL, "wss://", 6) == 0);
    if (isSecure && !WiFi_app_isTimeSynchronized()) return "Synchronizing clock";
    return AuctionAPI_isWSConnected() ? "Synchronizing auction" : "Connecting to server";
}

bool AuctionAPI_beginRequest(JsonDocument& request) {
    if (!AuctionAPI_isWSConnected()) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending) { xSemaphoreGive(s_mutex); return false; }
    s_pending = ++s_wireSequence;
    if (!s_pending) s_pending = ++s_wireSequence;
    request["requestId"] = s_pending;
    request["version"] = AUCTION_PROTOCOL_VERSION;
    strlcpy(s_pendingAction, request["action"] | "request", sizeof(s_pendingAction));
    s_messages.clearReply(); s_sentAt = millis();
    xSemaphoreGive(s_mutex);
    char body[1024];
    if (request.overflowed() || measureJson(request) >= sizeof(body)) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_pending = 0;
        xSemaphoreGive(s_mutex);
        Serial.printf("[WS] Request too large: action=%s\n", s_pendingAction);
        return false;
    }
    size_t bodyLength = serializeJson(request, body, sizeof(body));
    Serial.printf("[WS] Sending request: action=%s reqId=%u (bytes=%u): %s\n",
                  s_pendingAction, s_pending, (unsigned)bodyLength, body);
    int sent = esp_websocket_client_send_text(s_client, body, bodyLength, pdMS_TO_TICKS(100));
    // Even a failed/partial send may have reached the server. Bid recovery uses its operation ID.
    if (sent != static_cast<int>(bodyLength)) {
        Serial.printf("[WS] Send interrupted: action=%s bytes=%d expected=%u\n", s_pendingAction, sent, (unsigned)bodyLength);
        AuctionAPI_restartTransport();
    }
    return true;
}

bool AuctionAPI_pollResponse(JsonDocument& response) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (!s_pending) { xSemaphoreGive(s_mutex); return false; }
    if (s_messages.replyLength()) {
        auto err = AuctionAPI_decodeMessage(response, s_messages.reply(), s_messages.replyLength());
        if (err) Serial.printf("[WS] Response JSON rejected: action=%s error=%s bytes=%u capacity=%u used=%u heap=%u largest=%u\n",
            s_pendingAction, err.c_str(), (unsigned)s_messages.replyLength(), (unsigned)response.capacity(),
            (unsigned)response.memoryUsage(), ESP.getFreeHeap(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        else Serial.printf("[API] %s: %lu ms total, %u ms server\n", s_pendingAction, (unsigned long)(millis() - s_sentAt), response["serverMs"] | 0U);
        s_messages.clearReply(); s_pending = 0;
        xSemaphoreGive(s_mutex);
        if (err) { response.clear(); response["success"] = false; response["uncertain"] = true; response["error"] = "Invalid server response"; AuctionAPI_restartTransport(); }
        return true;
    }
    if (!AuctionAPI_isWSConnected() || millis() - s_sentAt >= AUCTION_REQUEST_TIMEOUT_MS) {
        Serial.printf("[WS] Request interrupted: action=%s elapsed=%lu ms reason=%s\n", s_pendingAction,
            (unsigned long)(millis() - s_sentAt), AuctionAPI_isWSConnected() ? "response timeout" : "connection lost");
        s_pending = 0;
        xSemaphoreGive(s_mutex);
        response["success"] = false; response["uncertain"] = true; response["error"] = "Connection interrupted";
        AuctionAPI_restartTransport();
        return true;
    }
    xSemaphoreGive(s_mutex);
    return false;
}

// =========================================================================
// JSON Payload Parsers (Auction List & Active Item Details)
// =========================================================================

void AuctionAPI_parseAuctions(JsonObject data, AuctionResponse* out) {
    *out = {};
    out->total = data["total"] | 0; out->offset = data["offset"] | 0;
    for (JsonObject obj : data["auctions"].as<JsonArray>()) {
        if (out->count >= 5) break;
        auto& item = out->items[out->count++];
        strlcpy(item.id, obj["id"] | "", sizeof(item.id));
        strlcpy(item.name, obj["name"] | "", sizeof(item.name));
        strlcpy(item.auctionCode, obj["auction_code"] | "", sizeof(item.auctionCode));
        strlcpy(item.auctionType, obj["auction_type"] | "", sizeof(item.auctionType));
        strlcpy(item.status, obj["status"] | "", sizeof(item.status));
        strlcpy(item.regStart, obj["registration_start"] | obj["registrationStart"] | obj["reg_start"] | "", sizeof(item.regStart));
        strlcpy(item.regEnd, obj["registration_end"] | obj["registrationEnd"] | obj["reg_end"] | "", sizeof(item.regEnd));
        strlcpy(item.startTime, obj["auction_start"] | obj["start_time"] | "", sizeof(item.startTime));
        strlcpy(item.endTime, obj["auction_end"] | "", sizeof(item.endTime));
        item.entryFee = obj["entry_fee"] | 0.0f;
        item.itemsCount = obj["items_count"] | 0; item.registeredCount = obj["registered_count"] | 0;
    }
}

void AuctionAPI_parseItems(JsonObject data, GemItemDetail* out) {
    *out = {};
    JsonObject auction = data["auction"];
    bool tender = !strcmp(auction["auction_type"] | "", "tender_base_fixed_bid");
    JsonObject item = tender ? data["allItems"][0].as<JsonObject>() : data["currentItem"].as<JsonObject>();
    strlcpy(out->auctionId, auction["id"] | "", sizeof(out->auctionId));
    strlcpy(out->auctionName, auction["name"] | "", sizeof(out->auctionName));
    strlcpy(out->auctionType, auction["auction_type"] | "", sizeof(out->auctionType));
    strlcpy(out->auctionStatus, auction["status"] | "", sizeof(out->auctionStatus));
    out->totalItems = data["totalItems"] | 0; out->itemIndex = data["offset"] | 0;
    if (item.isNull()) return;
    strlcpy(out->itemId, item["id"] | "", sizeof(out->itemId));
    strlcpy(out->itemName, item["name"] | "", sizeof(out->itemName));
    strlcpy(out->description, item["description"] | "", sizeof(out->description));
    strlcpy(out->status, item["status"] | "", sizeof(out->status));
    const char* end = item["round_end_time"] | item["end_time"] | "";
    strlcpy(out->endTime, end, sizeof(out->endTime));
    out->startingPrice = item["starting_price"] | 0.0f;
    out->currentPrice = item["current_price"] | out->startingPrice;
    out->highestBid = out->currentPrice;
    out->minBidIncrement = item["min_bid_increment"] | 0.0f;
    out->bidCount = item["bidCount"] | 0;
    out->totalRegistered = item["registeredCount"] | 0;
    out->activeBidders = item["activeBiddersCount"] | 0;
    out->hasActiveItem = !strcmp(out->status, "active") || !strcmp(out->status, "open");
    strlcpy(out->previousItemId, data["previousItem"]["id"] | "", sizeof(out->previousItemId));
    strlcpy(out->previousItemName, data["previousItem"]["name"] | "", sizeof(out->previousItemName));
    strlcpy(out->nextItemId, data["nextItem"]["id"] | "", sizeof(out->nextItemId));
    strlcpy(out->nextItemName, data["nextItem"]["name"] | "", sizeof(out->nextItemName));
}

#endif // !defined(AUCTION_API_NATIVE_TEST)
