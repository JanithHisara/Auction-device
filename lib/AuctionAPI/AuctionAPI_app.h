#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "AuctionAPI_driver.h"

extern TaskHandle_t AuctionAPIAppHandle;

// Commands sent from the Display UI task to the background AuctionAPI worker.
enum class AuctionCommandType : uint8_t {
    RefreshList, VerifyPIN, Authenticate, FetchItem, NextItem, PrevItem,
    PlaceBid, EndSession, NextAuctions, PrevAuctions
};

// Request payload queued by the UI; cardGeneration guards against stale NFC card reads.
struct AuctionCommand {
    AuctionCommandType type;
    uint32_t requestId;
    char auctionId[48];
    char auctionType[48];
    char itemId[48];
    char uid[32];
    uint32_t cardGeneration;
    char pin[5];
    char expectedEnd[32];
    float amount;
    bool forceSnapshot;
    int offset;
};

// Response returned to the UI after a command finishes or times out.
struct AuctionResult {
    AuctionCommandType type;
    uint32_t requestId;
    uint32_t revision;
    bool success;
    char message[128];
};

// Thread-safe snapshot of auction, item, bidder, and connection state read by Display_app.
struct AuctionUISnapshot {
    AuctionResponse auctions;
    GemItemDetail item;
    NFCOwnerInfo owner;
    uint32_t cardGeneration;
    bool listLoaded;
    bool itemReady;
    bool tender;
    bool backendOnline;
    bool streamConnected;
    bool bidUnresolved;
    uint32_t lastBidRequestId;
    uint8_t lastBidState; // 1 pending, 2 accepted, 3 unknown, 4 rejected
    char lastBidMessage[96];
    bool requiresPIN;
    uint32_t accessDenialSequence;
    char accessDenialMessage[96];
    char connectionStatus[48];
    bool hasOwnBid;
    float ownBid;
    int cachedItemCount;
    uint32_t revision;
};

bool AuctionAPI_app_init();
void AuctionAPI_app(void* pvParameters);
bool AuctionAPI_sendCommand(const AuctionCommand& command);
bool AuctionAPI_readResult(AuctionResult* result);
bool AuctionAPI_getUISnapshot(AuctionUISnapshot* outSnapshot);
