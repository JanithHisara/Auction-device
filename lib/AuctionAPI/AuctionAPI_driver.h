#ifndef AUCTION_API_DRIVER_H
#define AUCTION_API_DRIVER_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include "AuctionAPI_hal.h"

// =========================================================================
// Data Models for Auction List
// =========================================================================

struct AuctionItem {
    char id[48];
    char name[64];
    char auctionCode[32];
    char auctionType[48];
    char status[32];
    char regStart[32];
    char regEnd[32];
    char startTime[32];
    char endTime[32];
    float entryFee;
    int itemsCount;
    int registeredCount;
};

struct AuctionResponse {
    int total;
    int count;
    int offset;
    AuctionItem items[5]; // Up to 5 cached auctions
};

// =========================================================================
// Data Models for Item / Gem Inside an Auction
// =========================================================================

struct GemItemDetail {
    char auctionId[48];
    char auctionName[64];
    char auctionType[48];
    char auctionStatus[32];
    char itemId[48];
    char itemName[64];
    char description[128];
    char status[32];
    char currency[8];
    char endTime[32];
    char previousItemId[48];
    char previousItemName[64];
    char nextItemId[48];
    char nextItemName[64];
    int totalItems;
    int itemIndex;
    float startingPrice;
    float currentPrice;
    float minBidIncrement;
    float highestBid;
    int bidCount;
    int activeBidders;
    int totalRegistered;
    bool hasActiveItem;
};

#define MAX_TENDER_ITEMS 10

struct TenderItemList {
    int totalItems;
    int currentIndex;
    GemItemDetail items[MAX_TENDER_ITEMS];
};

// =========================================================================
// Data Models for Authenticated NFC Card Owner
// =========================================================================

struct NFCOwnerInfo {
    bool isAuthenticated;
    char uid[32];
    char userId[48];
    char displayName[48];
    char email[64];
};

// Transport is owned by the API worker. The receive callback never touches LVGL.
bool AuctionAPI_transportInit();
void AuctionAPI_transportMaintain();
bool AuctionAPI_isWSConnected();
uint32_t AuctionAPI_connectionGeneration();
bool AuctionAPI_beginRequest(JsonDocument& request);
bool AuctionAPI_pollResponse(JsonDocument& response);
void AuctionAPI_restartTransport();
void AuctionAPI_eventSequences(uint32_t* list, uint32_t* item);
void AuctionAPI_parseAuctions(JsonObject data, AuctionResponse* result);
void AuctionAPI_parseItems(JsonObject data, GemItemDetail* result);
bool AuctionAPI_parseOwnBid(JsonObject data, const char* itemId, const char* userId, float* amount);
const char* AuctionAPI_transportStatus();

#endif // AUCTION_API_DRIVER_H
