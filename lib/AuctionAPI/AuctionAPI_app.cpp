#include "AuctionAPI_app.h"
#include "NFC_app.h"
#include "OTA_app.h"
#include <WiFi.h>
#include "esp_system.h"

TaskHandle_t AuctionAPIAppHandle = nullptr;
static QueueHandle_t s_commands = nullptr, s_results = nullptr;
static SemaphoreHandle_t s_snapshotMutex = nullptr;
static AuctionUISnapshot s_snapshot = {};
// Reserve the worker's response document before networking starts. Reusing this
// fixed pool avoids a large heap allocation failing after repeated UI/TLS use.
static StaticJsonDocument<AUCTION_WS_JSON_CAPACITY> s_response;
enum class Job { None, List, PIN, Card, Items, Bid, End, RestorePIN, RestoreCard, ClearCard, BidStatus };
static Job s_job = Job::None;
static AuctionCommand s_command = {};
static bool s_userRequest = false;
static char s_auctionId[48] = {}, s_pin[5] = {}, s_uid[32] = {}, s_bootId[33] = {};
static uint32_t s_cardGeneration = 0, s_generation = 0, s_operationSequence = 0;
static bool s_pinReady = false, s_cardReady = false, s_itemSynced = false, s_listSynced = false;
static bool s_needEnd = false, s_needClearCard = false;
static int s_itemOffset = 0;
static uint32_t s_listSequence = 0, s_itemSequence = 0, s_retryAt = 0, s_dirtyAt = 0;
static struct {
    bool active, reported;
    AuctionCommand command;
    char operationId[64];
    uint32_t started, checkAt;
} s_bid = {};

// =========================================================================
// Snapshot Synchronization & Session Cleanup Helpers
// =========================================================================

static void lockSnapshot() { xSemaphoreTake(s_snapshotMutex, portMAX_DELAY); }
static void unlockSnapshot() { ++s_snapshot.revision; xSemaphoreGive(s_snapshotMutex); }
static void result(const AuctionCommand& cmd, bool success, const char* message) {
    AuctionResult res = {};
    res.type = cmd.type; res.requestId = cmd.requestId; res.success = success;
    res.revision = s_snapshot.revision;
    strlcpy(res.message, message, sizeof(res.message));
    if (cmd.requestId) xQueueSend(s_results, &res, pdMS_TO_TICKS(50));
}
bool AuctionAPI_app_init() {
    if (!s_commands) s_commands = xQueueCreate(8, sizeof(AuctionCommand));
    if (!s_results) s_results = xQueueCreate(8, sizeof(AuctionResult));
    if (!s_snapshotMutex) s_snapshotMutex = xSemaphoreCreateMutex();
    return s_commands && s_results && s_snapshotMutex && AuctionAPI_transportInit();
}
bool AuctionAPI_sendCommand(const AuctionCommand& command) { return s_commands && xQueueSend(s_commands, &command, pdMS_TO_TICKS(100)) == pdTRUE; }
bool AuctionAPI_readResult(AuctionResult* out) { return s_results && out && xQueueReceive(s_results, out, 0) == pdTRUE; }
bool AuctionAPI_getUISnapshot(AuctionUISnapshot* out) {
    if (!out || !s_snapshotMutex || xSemaphoreTake(s_snapshotMutex, pdMS_TO_TICKS(20)) != pdTRUE) return false;
    *out = s_snapshot; xSemaphoreGive(s_snapshotMutex); return true;
}
static void clearCard() {
    s_uid[0] = 0; s_cardGeneration = 0; s_cardReady = false; s_itemSynced = false; s_needClearCard = true;
    lockSnapshot();
    s_snapshot.owner = {}; s_snapshot.cardGeneration = 0; s_snapshot.item = {};
    s_snapshot.itemReady = false; s_snapshot.hasOwnBid = false; s_snapshot.ownBid = 0;
    s_snapshot.cachedItemCount = 0; s_snapshot.streamConnected = false;
    s_snapshot.accessDenialMessage[0] = 0;
    unlockSnapshot();
}
static bool start(Job job, const char* action, const AuctionCommand* command = nullptr) {
    StaticJsonDocument<1024> request;
    request["action"] = action;
    if (command) {
        if (command->auctionId[0]) request["auctionId"] = command->auctionId;
        if (command->uid[0]) request["nfcUid"] = command->uid;
    }
    switch (job) {
        case Job::List: request["offset"] = command ? command->offset : s_snapshot.auctions.offset; break;
        case Job::PIN: request["password"] = command->pin; break;
        case Job::RestorePIN: request["auctionId"] = s_auctionId; request["password"] = s_pin; break;
        case Job::RestoreCard: request["nfcUid"] = s_uid; break;
        case Job::Items: request["auctionId"] = s_auctionId; request["offset"] = s_itemOffset; break;
        case Job::Bid:
            request["gemId"] = command->itemId; request["amount"] = command->amount; request["operationId"] = s_bid.operationId;
            if (command->expectedEnd[0]) request["expectedEnd"] = command->expectedEnd;
            break;
        case Job::BidStatus: request["operationId"] = s_bid.operationId; break;
        default: break;
    }
    if (!AuctionAPI_beginRequest(request)) {
        if (job == Job::Bid) {
            s_bid.active = false;
            lockSnapshot(); s_snapshot.bidUnresolved = false; unlockSnapshot();
        }
        if (command) result(*command, false, "Connection interrupted. Try again.");
        return false;
    }
    s_job = job; s_userRequest = command != nullptr;
    if (command) s_command = *command;
    return true;
}
// =========================================================================
// Server Response & Bid Recovery Handler
// =========================================================================

static void acceptedBid(JsonObject data) {
    lockSnapshot();
    if (!strcmp(s_snapshot.owner.uid, s_bid.command.uid) && !strcmp(s_snapshot.item.itemId, s_bid.command.itemId)) {
        s_snapshot.hasOwnBid = true; s_snapshot.ownBid = data["bid"]["bid_amount"] | s_bid.command.amount;
    }
    s_snapshot.bidUnresolved = false;
    s_snapshot.lastBidRequestId = s_bid.command.requestId; s_snapshot.lastBidState = 2;
    strlcpy(s_snapshot.lastBidMessage, "Bid accepted", sizeof(s_snapshot.lastBidMessage));
    unlockSnapshot();
    if (!s_bid.reported) result(s_bid.command, true, "Bid accepted");
    s_bid.active = false; s_itemSynced = false;
}
static void handleResponse(JsonDocument& response) {
    bool ok = response["success"] | false, uncertain = response["uncertain"] | false;
    const char* message = response["error"] | "Request failed";
    JsonObject data = response["data"];
    uint32_t sequence = response["sequence"] | 0U;
    Job job = s_job; s_job = Job::None;
    if (!ok) {
        if (!strcmp(response["code"] | "", "AUCTION_ACCESS_DENIED")) {
            // An authoritative denial must remove any cached private item data,
            // including when it arrives on a background refresh or PIN restore.
            clearCard();
            lockSnapshot();
            ++s_snapshot.accessDenialSequence;
            strlcpy(s_snapshot.accessDenialMessage, message, sizeof(s_snapshot.accessDenialMessage));
            if (job == Job::Bid) {
                s_bid.active = false; s_snapshot.bidUnresolved = false;
                s_snapshot.lastBidState = 4;
                strlcpy(s_snapshot.lastBidMessage, message, sizeof(s_snapshot.lastBidMessage));
            }
            unlockSnapshot();
            if (s_userRequest) result(s_command, false, message);
            s_retryAt = millis() + 1000;
            return; // Keep the selected auction and its verified PIN.
        }
        if (job == Job::Bid && uncertain) { s_bid.checkAt = millis() + 1000; return; }
        if (job == Job::BidStatus) { s_bid.checkAt = millis() + 5000; return; }
        if (job == Job::Bid) {
            s_bid.active = false; lockSnapshot(); s_snapshot.bidUnresolved = false;
            s_snapshot.lastBidState = 4;
            strlcpy(s_snapshot.lastBidMessage, message, sizeof(s_snapshot.lastBidMessage)); unlockSnapshot();
        }
        if (!uncertain && (job == Job::RestorePIN || job == Job::RestoreCard)) {
            clearCard(); memset(s_pin, 0, sizeof(s_pin)); s_auctionId[0] = 0; s_pinReady = false;
            lockSnapshot(); s_snapshot.requiresPIN = true; unlockSnapshot();
        }
        if (s_userRequest) result(s_command, false, message);
        s_retryAt = millis() + 1000; return;
    }
    switch (job) {
        case Job::List:
            lockSnapshot(); AuctionAPI_parseAuctions(data, &s_snapshot.auctions); s_snapshot.listLoaded = true; unlockSnapshot();
            s_listSynced = sequence >= s_listSequence; break;
        case Job::PIN:
            strlcpy(s_auctionId, s_command.auctionId, sizeof(s_auctionId)); strlcpy(s_pin, s_command.pin, sizeof(s_pin));
            memset(s_command.pin, 0, sizeof(s_command.pin)); s_pinReady = true; s_itemOffset = 0;
            lockSnapshot(); s_snapshot.requiresPIN = false; unlockSnapshot(); break;
        case Job::RestorePIN: s_pinReady = true; break;
        case Job::Card:
        case Job::RestoreCard: {
            const char* uid = job == Job::Card ? s_command.uid : s_uid;
            uint32_t generation = job == Job::Card ? s_command.cardGeneration : s_cardGeneration;
            if (!NFC_app_cardMatches(uid, generation)) { clearCard(); if (s_userRequest) result(s_command, false, "Card removed or changed"); return; }
            if (job == Job::Card) { strlcpy(s_uid, uid, sizeof(s_uid)); s_cardGeneration = generation; }
            s_cardReady = true; s_needClearCard = false; lockSnapshot();
            auto& owner = s_snapshot.owner; owner = {}; owner.isAuthenticated = true;
            strlcpy(owner.uid, s_uid, sizeof(owner.uid));
            strlcpy(owner.userId, data["user"]["id"] | "", sizeof(owner.userId));
            strlcpy(owner.displayName, data["user"]["displayName"] | "Bidder", sizeof(owner.displayName));
            strlcpy(owner.email, data["user"]["email"] | "", sizeof(owner.email));
            s_snapshot.cardGeneration = s_cardGeneration; unlockSnapshot(); break;
        }
        case Job::Items: {
            if (!s_uid[0] || !NFC_app_cardMatches(s_uid, s_cardGeneration)) { if (s_userRequest) result(s_command, false, "Card removed"); return; }
            lockSnapshot(); GemItemDetail item = {}; AuctionAPI_parseItems(data, &item);
            // Every snapshot supplies authoritative bidder-specific state, including
            // bids placed before this session or from the browser on the same account.
            s_snapshot.hasOwnBid = AuctionAPI_parseOwnBid(data, item.itemId, s_snapshot.owner.userId, &s_snapshot.ownBid);
            s_snapshot.item = item; s_snapshot.itemReady = true;
            s_snapshot.tender = !strcmp(item.auctionType, "tender_base_fixed_bid");
            s_snapshot.cachedItemCount = item.itemId[0] ? 1 : 0; unlockSnapshot();
            s_itemSynced = sequence >= s_itemSequence; break;
        }
        case Job::Bid: acceptedBid(data); return;
        case Job::BidStatus:
            if (!strcmp(data["state"] | "", "accepted")) acceptedBid(data);
            else if (!strcmp(data["state"] | "", "rejected")) {
                if (!s_bid.reported) result(s_bid.command, false, data["error"] | "Bid rejected");
                s_bid.active = false;
                lockSnapshot(); s_snapshot.bidUnresolved = false; s_snapshot.lastBidState = 4;
                strlcpy(s_snapshot.lastBidMessage, data["error"] | "Bid rejected", sizeof(s_snapshot.lastBidMessage)); unlockSnapshot();
            } else s_bid.checkAt = millis() + 5000;
            return;
        case Job::End: s_needEnd = false; s_needClearCard = false; break;
        case Job::ClearCard: s_needClearCard = false; break;
        default: break;
    }
    if (s_userRequest) result(s_command, true, "OK");
}

// =========================================================================
// Main WebSocket Worker Task (Handles Commands, Background Sync & Recovery)
// =========================================================================

void AuctionAPI_app(void*) {
    snprintf(s_bootId, sizeof(s_bootId), "%08lx%08lx%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random(), (unsigned long)esp_random(), (unsigned long)esp_random());
    JsonDocument& response = s_response;
    while (true) {
        if (OTA_app_isActive()) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        AuctionAPI_transportMaintain();
        bool connected = AuctionAPI_isWSConnected();
        uint32_t generation = AuctionAPI_connectionGeneration();
        if (generation != s_generation) {
            s_generation = generation; s_pinReady = false; s_cardReady = false; s_listSynced = false; s_itemSynced = false;
            s_listSequence = 0; s_itemSequence = 0;
        }
        if (!connected) { s_pinReady = false; s_cardReady = false; s_itemSynced = false; }
        if (s_uid[0] && !NFC_app_cardMatches(s_uid, s_cardGeneration)) clearCard();
        uint32_t listSequence, itemSequence; AuctionAPI_eventSequences(&listSequence, &itemSequence);
        if (listSequence != s_listSequence) {
            s_listSequence = listSequence;
            if (s_listSynced) {
                s_listSynced = false;
                s_dirtyAt = millis();
            }
        }
        if (itemSequence != s_itemSequence) {
            s_itemSequence = itemSequence;
            if (s_itemSynced) {
                s_itemSynced = false;
                s_dirtyAt = millis();
            }
        }
        if (s_job != Job::None && AuctionAPI_pollResponse(response)) { handleResponse(response); response.clear(); }
        if (s_bid.active && !s_bid.reported && millis() - s_bid.started > 30000) {
            lockSnapshot(); s_snapshot.lastBidState = 3; unlockSnapshot();
            result(s_bid.command, false, "Bid result unknown. Checking server."); s_bid.reported = true;
        }
        if (connected && s_job == Job::None && static_cast<int32_t>(millis() - s_retryAt) >= 0) {
            AuctionCommand cmd = {};
            if (xQueueReceive(s_commands, &cmd, 0) == pdTRUE) {
                if (cmd.type == AuctionCommandType::EndSession) {
                    clearCard(); memset(s_pin, 0, sizeof(s_pin)); s_auctionId[0] = 0; s_pinReady = false; s_needEnd = true;
                    start(Job::End, "end_session", &cmd);
                } else if (cmd.type == AuctionCommandType::RefreshList || cmd.type == AuctionCommandType::NextAuctions || cmd.type == AuctionCommandType::PrevAuctions) {
                    start(Job::List, "get_auctions", &cmd);
                } else if (cmd.type == AuctionCommandType::VerifyPIN) {
                    clearCard(); s_needEnd = false; s_needClearCard = false; s_pinReady = false; start(Job::PIN, "verify_pin", &cmd);
                } else if (!s_pinReady || (cmd.type != AuctionCommandType::Authenticate && !s_cardReady)) {
                    if (!s_pin[0]) result(cmd, false, "Verify auction PIN again.");
                    else if (!s_uid[0] && cmd.type != AuctionCommandType::Authenticate)
                        result(cmd, false, "Scan a registered NFC card first.");
                    else xQueueSendToFront(s_commands, &cmd, 0);
                } else if (cmd.type == AuctionCommandType::Authenticate) {
                    if (!NFC_app_cardMatches(cmd.uid, cmd.cardGeneration)) result(cmd, false, "Card removed or changed");
                    else start(Job::Card, "identify_card", &cmd);
                } else if (cmd.type == AuctionCommandType::FetchItem && !cmd.forceSnapshot &&
                           s_itemSynced && s_snapshot.itemReady && !strcmp(cmd.auctionId, s_auctionId)) {
                    // Card identification may already have started a background snapshot.
                    // Use that fresh result instead of fetching the same item twice.
                    result(cmd, true, "OK");
                } else if (cmd.type == AuctionCommandType::PlaceBid) {
                    if (s_bid.active) result(cmd, false, "Previous bid result is still unknown.");
                    else if (strcmp(cmd.itemId, s_snapshot.item.itemId) || !NFC_app_cardMatches(cmd.uid, cmd.cardGeneration)) result(cmd, false, "Item or card changed. Refresh first.");
                    else {
                        s_bid = {}; s_bid.active = true; s_bid.command = cmd; s_bid.started = millis();
                        snprintf(s_bid.operationId, sizeof(s_bid.operationId), "%s_%lu", s_bootId, (unsigned long)++s_operationSequence);
                        lockSnapshot(); s_snapshot.bidUnresolved = true;
                        s_snapshot.lastBidRequestId = cmd.requestId; s_snapshot.lastBidState = 1;
                        s_snapshot.lastBidMessage[0] = 0; unlockSnapshot(); start(Job::Bid, "bid", &cmd);
                    }
                } else {
                    if (cmd.type == AuctionCommandType::NextItem && s_snapshot.item.totalItems) s_itemOffset = (s_snapshot.item.itemIndex + 1) % s_snapshot.item.totalItems;
                    if (cmd.type == AuctionCommandType::PrevItem && s_snapshot.item.totalItems) s_itemOffset = (s_snapshot.item.itemIndex + s_snapshot.item.totalItems - 1) % s_snapshot.item.totalItems;
                    s_itemSynced = false; start(Job::Items, "get_items", &cmd);
                }
            }
            if (s_job == Job::None) {
                if (s_needEnd) start(Job::End, "end_session");
                else if (s_needClearCard) start(Job::ClearCard, "clear_card");
                else if (s_pin[0] && !s_pinReady) start(Job::RestorePIN, "verify_pin");
                else if (s_uid[0] && s_pinReady && !s_cardReady) start(Job::RestoreCard, "identify_card");
                else if (s_bid.active && s_cardReady && !strcmp(s_uid, s_bid.command.uid) && static_cast<int32_t>(millis() - s_bid.checkAt) >= 0) start(Job::BidStatus, "bid_status");
                else if (!s_listSynced && millis() - s_dirtyAt >= 150) start(Job::List, "get_auctions");
                else if (s_cardReady && !s_itemSynced && millis() - s_dirtyAt >= 150) start(Job::Items, "get_items");
            }
        } else if (!connected && s_job == Job::None) {
            AuctionCommand cmd;
            if (xQueueReceive(s_commands, &cmd, 0) == pdTRUE) {
                if (cmd.type == AuctionCommandType::EndSession) { clearCard(); memset(s_pin, 0, sizeof(s_pin)); s_auctionId[0] = 0; s_needEnd = true; result(cmd, true, "Session ended"); }
                else result(cmd, false, "Connecting to server. Try again.");
            }
        }
        lockSnapshot();
        bool live = connected && s_cardReady && s_snapshot.itemReady && !s_snapshot.bidUnresolved;
        bool changed = s_snapshot.backendOnline != connected || s_snapshot.streamConnected != live;
        s_snapshot.backendOnline = connected; s_snapshot.streamConnected = live;
        strlcpy(s_snapshot.connectionStatus, !connected ? AuctionAPI_transportStatus() : s_snapshot.bidUnresolved ? "Checking pending bid" : (s_cardReady && s_snapshot.itemReady) ? "Live" : "Connected", sizeof(s_snapshot.connectionStatus));
        if (changed) ++s_snapshot.revision;
        xSemaphoreGive(s_snapshotMutex);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
