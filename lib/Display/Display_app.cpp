#include "Display_app.h"
#include <string.h>

namespace {

// Apply the auction lock to every screen transition, including recovery paths.
DisplayScreen auctionScreen(DisplayScreen requested, bool locked, bool pinVerified) {
    if (locked && (requested == SCREEN_BOOT || requested == SCREEN_WIFI_WAIT ||
                   requested == SCREEN_AUCTION_LIST || requested == SCREEN_AP_MODE)) {
        return pinVerified ? SCREEN_NFC_SCAN : SCREEN_PIN;
    }
    return requested;
}

bool eraseLastDigit(char* value) {
    if (!value || !value[0]) return false;
    value[strlen(value) - 1] = '\0';
    return true;
}

} // namespace

#if !defined(DISPLAY_APP_NATIVE_TEST)
#include "Display_driver.h"
#include "Display_assets.h"
#include "AuctionAPI_app.h"
#include "Battery_app.h"
#include "Input_app.h"
#include "NFC_app.h"
#include "APMode_app.h"
#include "APMode_hal.h"
#include "OTA_app.h"
#include <WiFi.h>
#include <lvgl.h>
#include <time.h>
#include <math.h>
#include <new>

TaskHandle_t DisplayAppHandle = NULL;

// Widgets and UI state belong exclusively to this task.
static DisplayScreen s_screen = SCREEN_BOOT;
enum class Action : uint8_t { Previous, Next, Back, Refresh, Digit, Clear, Confirm, OpenBid, Backspace, TriggerOTA };
static QueueHandle_t s_actions = NULL;
static AuctionUISnapshot* s_data = nullptr;
static AuctionItem s_selected = {};
static GemItemDetail s_bidItem = {};
static int s_auctionIndex = 0;
static char s_browsedAuctionId[48] = {};
static uint32_t s_requestSequence = 0, s_pendingRequest = 0;
static AuctionCommandType s_pendingType = AuctionCommandType::EndSession;
static char s_pin[5] = {}, s_amount[16] = {};
static uint32_t s_attemptedCardGeneration = 0;
static bool s_bidConfirmSelected = true, s_resultOK = false;
static uint32_t s_bidRequestId = 0;
static bool s_pinVerified = false;
static bool s_auctionLocked = false; // Cleared only by restarting the device.
static uint32_t s_expectedCardGeneration = 0;
static char s_expectedCardUid[32] = {};
static BatteryData s_displayBattery = {-1.0f, 0.0f, 0.0f, false, false, 0};
static char s_resultMessage[128] = {};
static const char* s_loadingText = "Loading items...";

// Original firmware palette.
static const uint32_t BG = 0x1E1E24, CARD = 0x2B2B36, BORDER = 0x3A3A4A;
static const uint32_t PRIMARY = 0x5C9ACF, SUCCESS = 0x68B382, DANGER = 0xD96B6B;
static const uint32_t WARNING = 0xD19A66, TEXT = 0xFFFFFF, MUTED = 0xA6A6B5;
static lv_obj_t *s_root, *s_content, *s_header, *s_battery, *s_wifi, *s_backend, *s_clock;
static lv_obj_t *s_overlay = NULL, *s_modalMessage = NULL, *s_bidText = NULL;
static lv_obj_t *s_confirmButton = NULL, *s_cancelButton = NULL;
static lv_obj_t *s_toast = NULL, *s_toastText = NULL;
static uint32_t s_toastUntil = 0;
static lv_img_dsc_t s_logoDescriptor = {};
struct Widgets {
    lv_obj_t *title, *status, *code, *card, *note, *page, *button, *buttonText;
    lv_obj_t *rows[8], *tiles[2], *tileText[2], *pinBoxes[4];
    lv_obj_t *user, *price, *ownBid, *empty, *left, *right;
    lv_obj_t *otaBar, *otaSpinner;
};
static Widgets s_w = {};

static void switchScreen(DisplayScreen next);
static void refreshScreen();
static void handleAction(Action action, char value = 0);
static void guardCardPresence();

static bool currentCardAuthorized()
{
    return s_pinVerified && s_data && s_data->owner.isAuthenticated &&
        s_data->cardGeneration == s_expectedCardGeneration &&
        !strcmp(s_data->owner.uid, s_expectedCardUid) &&
        NFC_app_cardMatches(s_expectedCardUid, s_expectedCardGeneration);
}

bool Display_app_init()
{
    if (!s_data) s_data = new (std::nothrow) AuctionUISnapshot{};
    if (!s_actions) s_actions = xQueueCreate(12, sizeof(Action));
    return s_actions && s_data;
}
static void post(Action action)
{
    if (s_actions) xQueueSend(s_actions, &action, 0);
}

// =========================================================================
// LVGL Widget Helpers, Formatting & Header Bar
// =========================================================================

// Zero padding keeps layout independent of the default LVGL theme.
static lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, uint32_t color, int radius = 0)
{
    lv_obj_t* object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, w, h);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(object, radius, 0);
    lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    return object;
}
static lv_obj_t* label(lv_obj_t* parent, int x, int y, int width, const char* caption,
                       uint32_t color = TEXT, const lv_font_t* font = &lv_font_montserrat_14)
{
    lv_obj_t* object = lv_label_create(parent);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_width(object, width);
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_height(object, font->line_height);
    lv_label_set_long_mode(object, LV_LABEL_LONG_DOT);
    lv_label_set_text(object, caption);
    return object;
}
static void text(lv_obj_t* object, const char* value)
{
    if (object && strcmp(lv_label_get_text(object), value)) lv_label_set_text(object, value);
}
static void hidden(lv_obj_t* object, bool hide)
{
    if (!object) return;
    if (hide) lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(object, LV_OBJ_FLAG_HIDDEN);
}
static void border(lv_obj_t* object, uint32_t color, int width = 1)
{
    lv_obj_set_style_border_width(object, width, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(color), 0);
}
static void marquee(lv_obj_t* object) { lv_label_set_long_mode(object, LV_LABEL_LONG_SCROLL_CIRCULAR); }
static void wrap(lv_obj_t* object, int height)
{
    lv_label_set_long_mode(object, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(object, height);
}
static void centered(lv_obj_t* object) { lv_obj_set_style_text_align(object, LV_TEXT_ALIGN_CENTER, 0); }
static void buttonEvent(lv_event_t* event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED)
        post(static_cast<Action>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event))));
}
static lv_obj_t* button(lv_obj_t* parent, int x, int y, int w, int h, const char* caption,
                        Action action, uint32_t color = PRIMARY)
{
    lv_obj_t* object = lv_btn_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, w, h);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(object, 10, 0);
    lv_obj_t* captionLabel = label(object, 0, 0, w - 8, caption);
    centered(captionLabel);
    lv_obj_center(captionLabel);
    lv_obj_add_event_cb(object, buttonEvent, LV_EVENT_CLICKED,
        reinterpret_cast<void*>(static_cast<uintptr_t>(action)));
    return object;
}
static void toast(const char* message, uint32_t color = WARNING)
{
    text(s_toastText, message);
    border(s_toast, color);
    hidden(s_toast, false);
    s_toastUntil = millis() + 2200;
}
static void clearOverlay()
{
    if (s_overlay) lv_obj_del(s_overlay);
    s_overlay = s_modalMessage = s_bidText = s_confirmButton = s_cancelButton = NULL;
}
static lv_obj_t* modal(int height)
{
    clearOverlay();
    s_overlay = box(lv_layer_top(), 0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, 0x000000);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_80, 0);
    lv_obj_t* card = box(s_overlay, 10, (DISPLAY_HEIGHT - height) / 2, 220, height, CARD, 14);
    border(card, BORDER);
    return card;
}
static void spinner(lv_obj_t* parent, int x, int y, int size)
{
    lv_obj_t* object = lv_spinner_create(parent, 1000, 60);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, size, size);
    lv_obj_set_style_arc_color(object, lv_color_hex(BORDER), LV_PART_MAIN);
    lv_obj_set_style_arc_width(object, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_color(object, lv_color_hex(PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(object, 5, LV_PART_INDICATOR);
}
static void busyOverlay(const char* message, bool cancellable)
{
    lv_obj_t* card = modal(170);
    spinner(card, 83, 20, 54);
    s_modalMessage = label(card, 12, 90, 196, message);
    centered(s_modalMessage); wrap(s_modalMessage, 42);
    lv_obj_t* hint = label(card, 10, 145, 200, cancellable ? "D / BACK to cancel" : "Please wait...", MUTED, &lv_font_montserrat_12);
    centered(hint);
}
// Backend ISO timestamps are UTC. Display their calendar values in Colombo time.
static void formatDate(const char* iso, char* out, size_t length)
{
    struct tm date = {};
    if (!iso[0] || !strptime(iso, "%Y-%m-%dT%H:%M:%S", &date)) {
        strlcpy(out, "Not scheduled", length); return;
    }
    date.tm_isdst = -1;
    time_t value = mktime(&date);
    if (strchr(iso, 'Z')) value += 19800;
    localtime_r(&value, &date);
    strftime(out, length, "%d/%m %H:%M", &date);
}
static const char* modeName(const char* mode)
{
    if (strstr(mode, "tend") || strstr(mode, "seal")) return "Sealed Bid (Tender)";
    if (strstr(mode, "inc") || strstr(mode, "eng")) return "English Auction";
    return "Progressive Elimination";
}
static uint32_t statusColor(const char* status)
{
    if (!strcmp(status, "active") || !strcmp(status, "live")) return SUCCESS;
    if (!strcmp(status, "ended") || !strcmp(status, "closed") || !strcmp(status, "sold")) return DANGER;
    return WARNING;
}
static void statusCaption(const char* status, char* out, size_t length)
{
    strlcpy(out, status, length);
    for (char* p = out; *p; ++p) *p = *p == '_' ? ' ' : toupper(static_cast<unsigned char>(*p));
}
static void priceText(char* out, size_t length, const char* prefix, float amount, const char* currency)
{
    double absVal = fabs(static_cast<double>(amount));
    const char* suffix = "";
    double scaled = static_cast<double>(amount);

    if (absVal >= 1e9) {
        scaled /= 1e9;
        suffix = "B";
    } else if (absVal >= 1e6) {
        scaled /= 1e6;
        suffix = "M";
    } else if (absVal >= 1e3) {
        scaled /= 1e3;
        suffix = "K";
    }

    snprintf(out, length, "%s%s%s%.2f%s", prefix, currency, currency[0] ? " " : "", scaled, suffix);
}
static void buildHeader()
{
    s_header = box(s_root, 0, 0, DISPLAY_WIDTH, DISPLAY_HEADER_HEIGHT, CARD);
    s_battery = label(s_header, 8, 12, 68, "--%", TEXT, &lv_font_montserrat_12);
    s_backend = label(s_header, 79, 11, 18, LV_SYMBOL_LOOP, MUTED);
    s_wifi = label(s_header, 103, 11, 20, LV_SYMBOL_WIFI, MUTED);
    s_clock = label(s_header, 129, 13, 104, "--:-- --/--", MUTED, &lv_font_montserrat_12);
    lv_obj_set_style_text_align(s_clock, LV_TEXT_ALIGN_RIGHT, 0);
    box(s_header, 0, 39, DISPLAY_WIDTH, 1, BORDER);
}
static void updateHeader()
{
    BatteryData incoming;
    bool updated = Battery_readUpdate(&incoming);
    if (updated) s_displayBattery = incoming;
    const BatteryData& battery = s_displayBattery;
    bool ready = battery.isConnected;
    char value[40];
    static bool batteryDrawn = false;
    if (updated || !batteryDrawn) {
        if (ready && isfinite(battery.percentage)) {
            int percentage = constrain(static_cast<int>(roundf(battery.percentage)), 0, 100);
            const char* icon = battery.isCharging ? LV_SYMBOL_CHARGE : percentage < 15 ? LV_SYMBOL_BATTERY_EMPTY :
                percentage < 40 ? LV_SYMBOL_BATTERY_1 : percentage < 70 ? LV_SYMBOL_BATTERY_2 : LV_SYMBOL_BATTERY_FULL;
            snprintf(value, sizeof(value), "%s %d%%", icon, percentage);
            lv_obj_set_style_text_color(s_battery, lv_color_hex(percentage < 15 ? DANGER : TEXT), 0);
        } else strlcpy(value, LV_SYMBOL_BATTERY_EMPTY " --%", sizeof(value));
        text(s_battery, value);
        batteryDrawn = true;
    }
    bool wifi = WiFi.status() == WL_CONNECTED;
    lv_obj_set_style_text_color(s_wifi, lv_color_hex(wifi ? TEXT : MUTED), 0);
    lv_obj_set_style_text_color(s_backend, lv_color_hex(wifi && s_data->backendOnline ? SUCCESS : MUTED), 0);
    time_t now = time(NULL);
    if (now > 1700000000) {
        struct tm local; localtime_r(&now, &local);
        strftime(value, sizeof(value), "%H:%M %d/%m", &local);
    } else strlcpy(value, "--:-- --/--", sizeof(value));
    text(s_clock, value);
}
// =========================================================================
// Screen Builders & Live Data Refreshers
// =========================================================================

static void buildBoot()
{
    s_logoDescriptor.header.cf = LV_IMG_CF_TRUE_COLOR;
    s_logoDescriptor.header.w = 240; s_logoDescriptor.header.h = 80;
    s_logoDescriptor.data_size = sizeof(s_bootLogo);
    s_logoDescriptor.data = reinterpret_cast<const uint8_t*>(s_bootLogo);
    lv_obj_t* image = lv_img_create(s_content);
    lv_img_set_src(image, &s_logoDescriptor);
    lv_obj_set_pos(image, 0, 105);
    lv_obj_t* subtitle = label(s_content, 0, 210, 240, "AUCTIONHUB  /  BIDDING DEVICE", MUTED, &lv_font_montserrat_12);
    centered(subtitle);
}
static void buildWaiting(const char* title, const char* message, const char* hint)
{
    lv_obj_t* card = box(s_content, 20, 30, 200, 198, CARD, 14);
    border(card, BORDER); spinner(card, 72, 23, 56);
    s_w.title = label(card, 10, 96, 180, title, TEXT, &lv_font_montserrat_16); centered(s_w.title);
    s_w.note = label(card, 12, 126, 176, message, MUTED); centered(s_w.note); wrap(s_w.note, 58);
    s_w.page = label(s_content, 8, 249, 224, hint, MUTED, &lv_font_montserrat_12); centered(s_w.page);
}

static void buildAuction()
{
    s_w.card = box(s_content, 16, 4, 208, 234, CARD, 12); border(s_w.card, BORDER);
    s_w.title = label(s_w.card, 10, 6, 188, "", PRIMARY, &lv_font_montserrat_14); wrap(s_w.title, 32);
    box(s_w.card, 10, 40, 188, 1, BORDER);
    const char* icons[] = {LV_SYMBOL_LIST, LV_SYMBOL_EYE_OPEN, LV_SYMBOL_BELL, LV_SYMBOL_BELL, LV_SYMBOL_BELL, LV_SYMBOL_LOOP};
    for (int i = 0; i < 6; ++i) {
        label(s_w.card, 10, 46 + i * 20, 16, icons[i], i == 5 ? SUCCESS : PRIMARY, &lv_font_montserrat_12);
        s_w.rows[i] = label(s_w.card, 32, 46 + i * 20, 166, "", i == 5 ? SUCCESS : TEXT, &lv_font_montserrat_12);
        marquee(s_w.rows[i]);
    }
    s_w.rows[6] = label(s_w.card, 10, 174, 92, "", MUTED, &lv_font_montserrat_12);
    s_w.rows[7] = label(s_w.card, 106, 174, 92, "", MUTED, &lv_font_montserrat_12);
    s_w.note = label(s_w.card, 10, 198, 188, "", MUTED, &lv_font_montserrat_12); centered(s_w.note);
    s_w.left = label(s_content, 1, 112, 14, LV_SYMBOL_LEFT, PRIMARY);
    s_w.right = label(s_content, 225, 112, 14, LV_SYMBOL_RIGHT, PRIMARY);
    s_w.page = label(s_content, 30, 243, 180, "", MUTED, &lv_font_montserrat_12); centered(s_w.page);
    lv_obj_t* hint = label(s_content, 0, 263, 240, "[_] Refresh", MUTED, &lv_font_montserrat_12); centered(hint);
    s_w.empty = label(s_content, 20, 92, 200, "No auctions available.\nPress [_] to refresh.", MUTED);
    centered(s_w.empty); wrap(s_w.empty, 64);
}
static void refreshAuction()
{
    int count = s_data->auctions.count;
    bool empty = !s_data->listLoaded || count == 0;
    hidden(s_w.card, empty); hidden(s_w.empty, !empty);
    hidden(s_w.left, s_data->auctions.total < 2); hidden(s_w.right, s_data->auctions.total < 2);
    if (empty) {
        text(s_w.empty, s_data->listLoaded ? "No auctions available.\nPress [_] to refresh." : "Loading auctions...");
        text(s_w.page, ""); return;
    }
    s_auctionIndex = constrain(s_auctionIndex, 0, count - 1);
    const AuctionItem& auction = s_data->auctions.items[s_auctionIndex];
    strlcpy(s_browsedAuctionId, auction.id, sizeof(s_browsedAuctionId));
    char value[96], date[24];
    bool isSealedBid = strstr(auction.auctionType, "tend") || strstr(auction.auctionType, "seal");

    text(s_w.title, auction.name);
    text(s_w.rows[0], auction.auctionCode[0] ? auction.auctionCode : auction.id);
    text(s_w.rows[1], modeName(auction.auctionType));

    formatDate(auction.regStart, date, sizeof(date));
    snprintf(value, sizeof(value), "Reg Start: %s", date); text(s_w.rows[2], value);

    if (isSealedBid) {
        formatDate(auction.startTime, date, sizeof(date));
        snprintf(value, sizeof(value), "Start: %s", date); text(s_w.rows[3], value);
        formatDate(auction.endTime, date, sizeof(date));
        snprintf(value, sizeof(value), "End: %s", date); text(s_w.rows[4], value);
    } else {
        formatDate(auction.regEnd, date, sizeof(date));
        snprintf(value, sizeof(value), "Reg Close: %s", date); text(s_w.rows[3], value);
        formatDate(auction.startTime, date, sizeof(date));
        snprintf(value, sizeof(value), "Start: %s", date); text(s_w.rows[4], value);
    }

    statusCaption(auction.status, value, sizeof(value)); text(s_w.rows[5], value);
    lv_obj_set_style_text_color(s_w.rows[5], lv_color_hex(statusColor(auction.status)), 0);
    snprintf(value, sizeof(value), "%s %d items", LV_SYMBOL_LIST, auction.itemsCount); text(s_w.rows[6], value);
    snprintf(value, sizeof(value), "%d bidders", auction.registeredCount); text(s_w.rows[7], value);
    priceText(value, sizeof(value), "Entry fee: ", auction.entryFee, ""); text(s_w.note, value);

    if (count < s_data->auctions.total)
        snprintf(value, sizeof(value), "%d / %d", s_data->auctions.offset + s_auctionIndex + 1, s_data->auctions.total);
    else snprintf(value, sizeof(value), "%d / %d", s_auctionIndex + 1, count);
    text(s_w.page, value);
}
static void buildPIN()
{
    s_w.title = label(s_content, 16, 18, 208, s_selected.name, PRIMARY, &lv_font_montserrat_16); marquee(s_w.title);
    lv_obj_t* card = box(s_content, 10, 60, 220, 155, CARD, 14); border(card, BORDER);
    lv_obj_t* title = label(card, 8, 14, 204, "Enter 4-digit PIN"); centered(title);
    for (int i = 0; i < 4; ++i) {
        lv_obj_t* cell = box(card, 16 + i * 48, 48, 40, 40, BG, 8); border(cell, BORDER, 2);
        s_w.pinBoxes[i] = label(cell, 0, 9, 40, "", TEXT, &lv_font_montserrat_20); centered(s_w.pinBoxes[i]);
    }
    s_w.note = label(card, 10, 108, 200, "", DANGER, &lv_font_montserrat_12); centered(s_w.note); wrap(s_w.note, 37);
    const char* instructions = s_auctionLocked ? "YES Confirm  # Clear\nRestart to exit" :
        "YES Confirm  # Clear  NO Back";
    lv_obj_t* hint = label(s_content, 8, 239, 224, instructions, MUTED, &lv_font_montserrat_12);
    centered(hint); wrap(hint, 35);
}
static void refreshPIN()
{
    size_t length = strlen(s_pin);
    for (int i = 0; i < 4; ++i) {
        text(s_w.pinBoxes[i], i < static_cast<int>(length) ? "*" : "");
        border(lv_obj_get_parent(s_w.pinBoxes[i]), i == static_cast<int>(length) ? PRIMARY : BORDER, 2);
    }
}
static void buildItem()
{
    s_w.title = label(s_content, 14, 5, 144, "", PRIMARY); marquee(s_w.title);
    s_w.status = label(s_content, 165, 6, 64, "", SUCCESS, &lv_font_montserrat_12);
    lv_obj_set_style_text_align(s_w.status, LV_TEXT_ALIGN_RIGHT, 0);
    s_w.code = label(s_content, 14, 28, 212, "", MUTED, &lv_font_montserrat_12); marquee(s_w.code);
    for (int i = 0; i < 2; ++i) {
        s_w.tiles[i] = box(s_content, 20 + 105 * i, 51, 95, 42, CARD, 8); border(s_w.tiles[i], BORDER, 2);
        lv_obj_t* caption = label(s_w.tiles[i], 5, 3, 85, i ? "NEXT" : "PREVIOUS", MUTED, &lv_font_montserrat_12);
        centered(caption);
        s_w.tileText[i] = label(s_w.tiles[i], 5, 21, 85, ""); centered(s_w.tileText[i]); marquee(s_w.tileText[i]);
    }
    s_w.left = label(s_content, 2, 63, 16, LV_SYMBOL_LEFT, PRIMARY);
    s_w.right = label(s_content, 224, 63, 16, LV_SYMBOL_RIGHT, PRIMARY);
    s_w.page = label(s_content, 14, 100, 212, "", MUTED, &lv_font_montserrat_12); centered(s_w.page);
    s_w.user = label(s_content, 20, 120, 200, "", PRIMARY); marquee(s_w.user);
    s_w.card = box(s_content, 15, 144, 210, 86, CARD, 12); border(s_w.card, BORDER);
    s_w.note = label(s_w.card, 12, 9, 186, ""); marquee(s_w.note);
    s_w.price = label(s_w.card, 12, 33, 186, "", TEXT, &lv_font_montserrat_16);
    s_w.ownBid = label(s_w.card, 12, 61, 186, "", WARNING, &lv_font_montserrat_12);
    s_w.button = button(s_content, 45, 242, 150, 32, "PLACE BID", Action::OpenBid);
    s_w.buttonText = lv_obj_get_child(s_w.button, 0);
    s_w.empty = label(s_content, 20, 165, 200, "", MUTED); centered(s_w.empty); wrap(s_w.empty, 58);
}
static bool itemOpen()
{
    return currentCardAuthorized() && s_data->streamConnected && s_data->itemReady && s_data->item.hasActiveItem && !strcmp(s_data->item.status, "active") &&
        (!strcmp(s_data->item.auctionStatus, "active") || !strcmp(s_data->item.auctionStatus, "live"));
}
static void refreshItem()
{
    const auto& item = s_data->item;
    char value[128];
    text(s_w.title, s_selected.name); text(s_w.code, s_selected.auctionCode);
    statusCaption(item.auctionStatus[0] ? item.auctionStatus : s_selected.status, value, sizeof(value)); text(s_w.status, value);
    lv_obj_set_style_text_color(s_w.status, lv_color_hex(statusColor(item.auctionStatus)), 0);
    bool hasItem = currentCardAuthorized() && s_data->itemReady && item.hasActiveItem;
    hidden(s_w.card, !hasItem); hidden(s_w.empty, hasItem);
    hidden(s_w.tiles[0], !hasItem); hidden(s_w.tiles[1], !hasItem);
    hidden(s_w.left, !hasItem || !s_data->tender);
    hidden(s_w.right, !hasItem || !s_data->tender);
    bool hasPrevious = item.previousItemId[0] != 0;
    bool hasNext = item.nextItemId[0] != 0;
    text(s_w.tileText[0], hasPrevious ? item.previousItemName : "No previous");
    text(s_w.tileText[1], hasNext ? item.nextItemName : "No next");
    lv_obj_set_style_text_color(s_w.tileText[0], lv_color_hex(hasPrevious ? TEXT : MUTED), 0);
    lv_obj_set_style_text_color(s_w.tileText[1], lv_color_hex(hasNext ? TEXT : MUTED), 0);
    lv_obj_set_style_text_color(s_w.left, lv_color_hex(hasPrevious ? PRIMARY : MUTED), 0);
    lv_obj_set_style_text_color(s_w.right, lv_color_hex(hasNext ? PRIMARY : MUTED), 0);
    if (s_data->tender && s_data->cachedItemCount < item.totalItems)
        snprintf(value, sizeof(value), "Item %d / %d", item.itemIndex + 1, item.totalItems);
    else if (hasItem) snprintf(value, sizeof(value), "Item %d / %d", item.itemIndex + 1, max(1, item.totalItems));
    else strlcpy(value, "C / # to refresh", sizeof(value));
    text(s_w.page, value);
    snprintf(value, sizeof(value), "User: %s", s_data->owner.isAuthenticated ? s_data->owner.displayName : "Scan NFC card"); text(s_w.user, value);
    text(s_w.note, s_data->streamConnected ? item.itemName : s_data->connectionStatus);
    priceText(value, sizeof(value), "Price: ", item.currentPrice, item.currency); text(s_w.price, value);
    if (s_data->hasOwnBid) priceText(value, sizeof(value), "My bid: ", s_data->ownBid, item.currency);
    else snprintf(value, sizeof(value), "My bid: --   |   %d bids", item.bidCount);
    text(s_w.ownBid, value);
    text(s_w.empty, !s_data->itemReady ? "Unable to load items.\nPress C to retry." : "No active item.\nWaiting for the auction host.");
    bool open = itemOpen();
    if (open) lv_obj_clear_state(s_w.button, LV_STATE_DISABLED); else lv_obj_add_state(s_w.button, LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(s_w.button, lv_color_hex(open ? PRIMARY : BORDER), 0);
    text(s_w.buttonText, !open ? (!s_data->streamConnected ? "CONNECTING..." : "BIDDING CLOSED") : s_data->tender && s_data->hasOwnBid ? "UPDATE BID" : "PLACE BID");
}
static void refreshBidFocus()
{
    if (s_confirmButton) border(s_confirmButton, s_bidConfirmSelected ? TEXT : SUCCESS, 2);
    if (s_cancelButton) border(s_cancelButton, s_bidConfirmSelected ? DANGER : TEXT, 2);
}
static void buildBidPopup()
{
    lv_obj_t* card = modal(234);
    lv_obj_t* title = label(card, 10, 12, 200, s_data->tender ? "ENTER YOUR BID" : "CONFIRM BID", PRIMARY, &lv_font_montserrat_16); centered(title);
    lv_obj_t* user = label(card, 12, 39, 196, s_data->owner.displayName, MUTED, &lv_font_montserrat_12); centered(user);
    lv_obj_t* item = label(card, 12, 61, 196, s_bidItem.itemName); centered(item); marquee(item);
    char value[80];
    priceText(value, sizeof(value), s_data->tender ? "Minimum: " : "Bid amount: ",
        s_data->tender ? s_bidItem.startingPrice : s_bidItem.currentPrice, s_bidItem.currency);
    lv_obj_t* minimum = label(card, 10, 86, 200, value, MUTED, &lv_font_montserrat_12); centered(minimum);
    lv_obj_t* amountBox = box(card, 20, 111, 180, 37, BG, 8); border(amountBox, BORDER);
    char bidBoxText[32];
    if (s_data->tender) {
        strlcpy(bidBoxText, s_amount[0] ? s_amount : "0.00", sizeof(bidBoxText));
    } else {
        priceText(bidBoxText, sizeof(bidBoxText), "", s_bidItem.currentPrice, "");
    }
    s_bidText = label(amountBox, 6, 8, 168, bidBoxText, TEXT, &lv_font_montserrat_16); centered(s_bidText);
    s_modalMessage = label(card, 10, 153, 200, s_data->tender ? "* Delete  B Decimal  C Clear" : "Confirm the displayed amount", MUTED, &lv_font_montserrat_12);
    centered(s_modalMessage); wrap(s_modalMessage, 30);
    s_cancelButton = button(card, 16, 190, 84, 32, "CANCEL", Action::Back, DANGER);
    s_confirmButton = button(card, 120, 190, 84, 32, "CONFIRM", Action::Confirm, SUCCESS);
    refreshBidFocus();
}
static void buildBidResult()
{
    lv_obj_t* card = modal(212);
    lv_obj_t* icon = label(card, 10, 14, 200, s_resultOK ? LV_SYMBOL_OK : LV_SYMBOL_WARNING,
        s_resultOK ? SUCCESS : DANGER, &lv_font_montserrat_20); centered(icon);
    lv_obj_t* title = label(card, 10, 49, 200, s_resultOK ? "BID ACCEPTED" : strstr(s_resultMessage, "unknown") ? "BID RESULT UNKNOWN" : "BID NOT ACCEPTED", s_resultOK ? SUCCESS : DANGER); centered(title);
    lv_obj_t* message = label(card, 16, 82, 188, s_resultMessage, TEXT, &lv_font_montserrat_12);
    centered(message); wrap(message, 73);
    button(card, 60, 168, 100, 32, "CLOSE", Action::Back);
}
static void buildAP()
{
    char titleText[40];
    char curVer[24] = {0};
    OTA_getCurrentVersion(curVer, sizeof(curVer));
    snprintf(titleText, sizeof(titleText), "WI-FI SETUP (v%s)", curVer);
    lv_obj_t* card = box(s_content, 16, 12, 208, 194, CARD, 14); border(card, BORDER);
    lv_obj_t* title = label(card, 8, 12, 192, titleText, PRIMARY, &lv_font_montserrat_14); centered(title);
    s_w.note = label(card, 14, 44, 180, "Starting access point...", TEXT); wrap(s_w.note, 138);
    lv_obj_t* hint = label(s_content, 8, 214, 224, "OK/A Update | D/BACK Exit", MUTED, &lv_font_montserrat_12); centered(hint);
    s_w.button = button(s_content, 45, 240, 150, 32, "UPDATE", Action::TriggerOTA, PRIMARY);
    s_w.buttonText = lv_obj_get_child(s_w.button, 0);
}
static void refreshAP()
{
    // Task existence is safe to query across cores; driver objects remain with their owner.
    char value[200];
    if (APMode_app_isRunning())
        snprintf(value, sizeof(value), "Connect your phone to\n%s\n\nPassword: %s\n\nOpen http://%s", AP_SSID, AP_PASS, AP_IP);
    else strlcpy(value, "Unable to start setup.\nPress BACK and retry.", sizeof(value));
    text(s_w.note, value);
}
static void buildOTA()
{
    lv_obj_t* card = box(s_content, 16, 20, 208, 224, CARD, 14); border(card, BORDER);
    lv_obj_t* title = label(card, 12, 16, 184, "FIRMWARE UPDATE", PRIMARY, &lv_font_montserrat_16); centered(title);

    s_w.otaSpinner = lv_spinner_create(card, 1000, 60);
    lv_obj_set_pos(s_w.otaSpinner, 84, 52);
    lv_obj_set_size(s_w.otaSpinner, 40, 40);
    lv_obj_set_style_arc_color(s_w.otaSpinner, lv_color_hex(BORDER), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_w.otaSpinner, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_w.otaSpinner, lv_color_hex(PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_w.otaSpinner, 4, LV_PART_INDICATOR);

    s_w.status = label(card, 12, 102, 184, "Checking for updates...", TEXT, &lv_font_montserrat_14);
    centered(s_w.status);

    char curVer[24] = {0};
    OTA_getCurrentVersion(curVer, sizeof(curVer));
    char noteInit[48];
    snprintf(noteInit, sizeof(noteInit), "Current: v%s", curVer);
    s_w.note = label(card, 12, 126, 184, noteInit, MUTED, &lv_font_montserrat_12);
    centered(s_w.note); wrap(s_w.note, 34);

    s_w.otaBar = lv_bar_create(card);
    lv_obj_set_pos(s_w.otaBar, 18, 174);
    lv_obj_set_size(s_w.otaBar, 172, 16);
    lv_bar_set_range(s_w.otaBar, 0, 100);
    lv_bar_set_value(s_w.otaBar, 0, LV_ANIM_OFF);
    lv_obj_set_style_anim_time(s_w.otaBar, 250, 0);
    lv_obj_set_style_bg_color(s_w.otaBar, lv_color_hex(BORDER), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_w.otaBar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(s_w.otaBar, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_w.otaBar, lv_color_hex(PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_w.otaBar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_w.otaBar, 8, LV_PART_INDICATOR);

    lv_obj_t* hint = label(s_content, 8, 254, 224, "Do not turn off the device", MUTED, &lv_font_montserrat_12);
    centered(hint);
}
static void refreshOTA()
{
    static OTAState s_lastState = OTAState::Idle;
    static uint8_t s_lastPct = 255;
    OTAProgress progress = {};
    OTA_app_getProgress(&progress);
    text(s_w.status, progress.statusText[0] ? progress.statusText : "Checking for updates...");
    text(s_w.note, progress.detailText);

    if (progress.state != s_lastState || progress.percent != s_lastPct) {
        s_lastState = progress.state;
        s_lastPct = progress.percent;

        bool checking = (progress.state == OTAState::Checking || progress.state == OTAState::Idle);
        hidden(s_w.otaSpinner, !checking);

        uint32_t barColor = PRIMARY;
        if (progress.state == OTAState::Success || progress.state == OTAState::UpToDate) barColor = SUCCESS;
        else if (progress.state == OTAState::Error) barColor = DANGER;

        lv_obj_set_style_text_color(s_w.status, lv_color_hex(
            progress.state == OTAState::Error ? DANGER :
            (progress.state == OTAState::Success || progress.state == OTAState::UpToDate) ? SUCCESS : TEXT), 0);
        lv_obj_set_style_bg_color(s_w.otaBar, lv_color_hex(barColor), LV_PART_INDICATOR);
        lv_bar_set_value(s_w.otaBar, progress.percent, LV_ANIM_ON);
    }
}
static void refreshScreen()
{
    switch (s_screen) {
        case SCREEN_AUCTION_LIST: refreshAuction(); break;
        case SCREEN_PIN: refreshPIN(); break;
        case SCREEN_ITEM:
        case SCREEN_BID_ENTRY:
        case SCREEN_BID_STATUS: refreshItem(); break;
        case SCREEN_AP_MODE: refreshAP(); break;
        case SCREEN_OTA: refreshOTA(); break;
        default: break;
    }
}
// =========================================================================
// Screen Switching & Request Dispatch Helpers
// =========================================================================

static void switchScreen(DisplayScreen next)
{
    next = auctionScreen(next, s_auctionLocked, s_pinVerified);
    if (s_screen == SCREEN_AP_MODE && next != SCREEN_AP_MODE) APMode_app_stop();
    if (next == SCREEN_AP_MODE && !APMode_app_isRunning() && !APMode_app_start()) toast("Unable to start Wi-Fi setup.", DANGER);
    clearOverlay(); lv_obj_clean(s_content); s_w = {};
    s_screen = next;
    hidden(s_header, next == SCREEN_BOOT);
    lv_obj_set_pos(s_content, 0, next == SCREEN_BOOT ? 0 : DISPLAY_HEADER_HEIGHT);
    lv_obj_set_height(s_content, next == SCREEN_BOOT ? DISPLAY_HEIGHT : DISPLAY_CONTENT_HEIGHT);
    switch (next) {
        case SCREEN_BOOT: buildBoot(); break;
        case SCREEN_WIFI_WAIT: buildWaiting("Connecting", "Waiting for Wi-Fi...", "C Retry"); break;
        case SCREEN_AUCTION_LIST: buildAuction(); break;
        case SCREEN_PIN: buildPIN(); break;
        case SCREEN_NFC_SCAN: buildWaiting("Scan NFC card", "Hold your registered card\nnear the reader.", "C Retry | Restart to exit"); break;
        case SCREEN_LOADING: buildWaiting("Please wait", s_loadingText, s_auctionLocked ? "Keep your NFC card present" : "D / BACK Cancel"); break;
        case SCREEN_ITEM: buildItem(); break;
        case SCREEN_BID_ENTRY: buildItem(); buildBidPopup(); break;
        case SCREEN_BID_STATUS: buildItem(); buildBidResult(); break;
        case SCREEN_AP_MODE: buildAP(); break;
        case SCREEN_OTA: buildOTA(); break;
    }
    refreshScreen();
}

static AuctionCommand command(AuctionCommandType type)
{
    AuctionCommand value = {};
    value.type = type;
    strlcpy(value.auctionId, s_selected.id, sizeof(value.auctionId));
    strlcpy(value.auctionType, s_selected.auctionType, sizeof(value.auctionType));
    NFCPresence card;
    NFC_app_getPresence(&card);
    strlcpy(value.uid, card.uid, sizeof(value.uid));
    value.cardGeneration = card.generation;
    return value;
}
static bool request(AuctionCommand& value)
{
    if (s_pendingRequest) return false;
    value.requestId = ++s_requestSequence;
    if (!value.requestId) value.requestId = ++s_requestSequence;
    if (!AuctionAPI_sendCommand(value)) { toast("Network queue busy. Try again.", DANGER); return false; }
    s_pendingRequest = value.requestId;
    s_pendingType = value.type;
    if (value.type == AuctionCommandType::Authenticate) {
        s_attemptedCardGeneration = value.cardGeneration;
        s_expectedCardGeneration = value.cardGeneration;
        strlcpy(s_expectedCardUid, value.uid, sizeof(s_expectedCardUid));
    }
    return true;
}
static bool backToAuctions()
{
    if (s_auctionLocked) { toast("Restart to change the auction."); return false; }
    if (s_pendingRequest && s_pendingType == AuctionCommandType::PlaceBid) return false;
    AuctionCommand stop = command(AuctionCommandType::EndSession);
    if (!AuctionAPI_sendCommand(stop)) { toast("Finishing request. Try BACK again."); return false; }
    s_pendingRequest = 0; // Late results from cancelled requests cannot change screens.
    s_pinVerified = false;
    s_attemptedCardGeneration = 0;
    s_expectedCardGeneration = 0;
    s_expectedCardUid[0] = 0;
    memset(s_pin, 0, sizeof(s_pin)); memset(s_amount, 0, sizeof(s_amount));
    switchScreen(SCREEN_AUCTION_LIST);
    return true;
}
static void enterAuction()
{
    if (s_auctionLocked) return;
    if (s_pendingRequest || !s_data->listLoaded || !s_data->auctions.count) return;
    if (WiFi.status() != WL_CONNECTED) { toast("Connect Wi-Fi before entering."); return; }
    s_auctionIndex = constrain(s_auctionIndex, 0, s_data->auctions.count - 1);
    s_selected = s_data->auctions.items[s_auctionIndex];
    s_pinVerified = false;
    s_attemptedCardGeneration = 0;
    memset(s_pin, 0, sizeof(s_pin));
    switchScreen(SCREEN_PIN);
}
static void fetchSelectedItem(bool forceSnapshot = false)
{
    AuctionCommand value = command(AuctionCommandType::FetchItem);
    value.forceSnapshot = forceSnapshot;
    if (request(value)) { s_loadingText = "Loading auction items..."; switchScreen(SCREEN_LOADING); }
}
static void openBid()
{
    if (!currentCardAuthorized()) { guardCardPresence(); return; }
    if (s_pendingRequest || !itemOpen()) { toast("This item is not open for bids."); return; }
    if (WiFi.status() != WL_CONNECTED) { toast("Wi-Fi disconnected. Reconnect first."); return; }
    s_bidItem = s_data->item;
    s_amount[0] = 0;
    // Each tender submission starts a fresh amount, including updates. Prefilling
    // the old bid as %.2f leaves two decimal digits and blocks further typing.
    if (!s_data->tender) snprintf(s_amount, sizeof(s_amount), "%.2f", s_bidItem.currentPrice);
    s_bidConfirmSelected = true;
    switchScreen(SCREEN_BID_ENTRY);
}
static void submitPIN()
{
    if (strlen(s_pin) != 4) { text(s_w.note, "Enter all four digits."); return; }
    AuctionCommand value = command(AuctionCommandType::VerifyPIN);
    strlcpy(value.pin, s_pin, sizeof(value.pin));
    // Wait for the result before allowing cancellation: a successful response
    // locks the auction even if a Back press arrives at the same time.
    if (request(value)) busyOverlay("Verifying PIN...", false);
    memset(value.pin, 0, sizeof(value.pin));
}
static void confirmBid()
{
    if (!currentCardAuthorized()) { guardCardPresence(); return; }
    if (!s_bidConfirmSelected) { switchScreen(SCREEN_ITEM); return; }
    char* end = NULL;
    float amount = strtof(s_amount, &end);
    if (!s_amount[0] || !end || *end || !isfinite(amount) || amount <= 0 ||
        (s_data->tender && amount < s_bidItem.startingPrice)) {
        text(s_modalMessage, "Enter a valid bid above the minimum.");
        lv_obj_set_style_text_color(s_modalMessage, lv_color_hex(DANGER), 0);
        return;
    }
    AuctionCommand value = command(AuctionCommandType::PlaceBid);
    strlcpy(value.itemId, s_bidItem.itemId, sizeof(value.itemId));
    strlcpy(value.expectedEnd, s_bidItem.endTime, sizeof(value.expectedEnd));
    value.amount = amount;
    if (request(value)) { s_bidRequestId = s_pendingRequest; busyOverlay("Submitting your bid...", false); }
}
static void editDigit(char digit)
{
    if (s_screen == SCREEN_PIN && digit >= '0' && digit <= '9') {
        size_t length = strlen(s_pin);
        if (length < 4) { s_pin[length] = digit; s_pin[length + 1] = 0; }
        text(s_w.note, ""); refreshPIN();
    } else if (s_screen == SCREEN_BID_ENTRY && s_data->tender) {
        size_t length = strlen(s_amount);
        if ((digit < '0' || digit > '9') && digit != '.') return;
        if (digit == '.' && strchr(s_amount, '.')) return;
        const char* point = strchr(s_amount, '.');
        if (point && strlen(point + 1) >= 2) return;
        if (length < sizeof(s_amount) - 1) {
            if (!length && digit == '.') { s_amount[0] = '0'; length = 1; }
            s_amount[length] = digit; s_amount[length + 1] = 0;
            text(s_bidText, s_amount);
        }
    }
}
// =========================================================================
// Keypad / Button Action Handlers & Server Response Routing
// =========================================================================

static void handleAction(Action action, char value)
{
    if (s_pendingRequest) {
        if (action == Action::Back && s_pendingType != AuctionCommandType::PlaceBid &&
            s_pendingType != AuctionCommandType::VerifyPIN) backToAuctions();
        return;
    }
    switch (action) {
        case Action::Back:
            if (s_screen == SCREEN_BID_ENTRY || s_screen == SCREEN_BID_STATUS) switchScreen(SCREEN_ITEM);
            else backToAuctions();
            break;
        case Action::Confirm:
            if (s_screen == SCREEN_AUCTION_LIST) enterAuction();
            else if (s_screen == SCREEN_PIN) submitPIN();
            else if (s_screen == SCREEN_ITEM) openBid();
            else if (s_screen == SCREEN_BID_ENTRY) confirmBid();
            else if (s_screen == SCREEN_BID_STATUS) switchScreen(SCREEN_ITEM);
            else if (s_screen == SCREEN_AP_MODE) handleAction(Action::TriggerOTA);
            break;
        case Action::TriggerOTA:
            if (s_screen == SCREEN_AP_MODE) {
                busyOverlay("Preparing update...", false);
                lv_timer_handler();
                OTA_app_requestAndReboot();
            }
            break;
        case Action::OpenBid: if (s_screen == SCREEN_ITEM) openBid(); break;
        case Action::Digit: editDigit(value); break;
        case Action::Backspace:
            if (s_screen == SCREEN_PIN) {
                eraseLastDigit(s_pin); text(s_w.note, ""); refreshPIN();
            } else if (s_screen == SCREEN_BID_ENTRY && s_data->tender) {
                eraseLastDigit(s_amount); text(s_bidText, s_amount[0] ? s_amount : "0.00");
            }
            break;
        case Action::Clear:
            if (s_screen == SCREEN_PIN) { s_pin[0] = 0; text(s_w.note, ""); refreshPIN(); }
            if (s_screen == SCREEN_BID_ENTRY && s_data->tender) { s_amount[0] = 0; text(s_bidText, "0.00"); }
            break;
        case Action::Previous:
        case Action::Next:
            if (s_screen == SCREEN_AUCTION_LIST && s_data->auctions.count) {
                int count = s_data->auctions.count;
                int next = s_auctionIndex + (action == Action::Next ? 1 : -1);
                if (s_data->auctions.total > count && (next < 0 || next >= count)) {
                    bool forward = action == Action::Next;
                    AuctionCommand value = command(forward ? AuctionCommandType::NextAuctions : AuctionCommandType::PrevAuctions);
                    int offset = s_data->auctions.offset;
                    value.offset = forward ? (offset + count >= s_data->auctions.total ? 0 : offset + count) :
                        (offset == 0 ? ((s_data->auctions.total - 1) / 5) * 5 : max(0, offset - 5));
                    request(value);
                } else {
                    s_auctionIndex = (next + count) % count;
                    refreshAuction();
                }
            } else if (s_screen == SCREEN_ITEM) {
                if (s_data->tender) {
                    if (!s_data->itemReady || s_data->cachedItemCount == 0) {
                        toast("No items are available.", PRIMARY); break;
                    }
                    AuctionCommand value = command(action == Action::Next ? AuctionCommandType::NextItem : AuctionCommandType::PrevItem);
                    request(value);
                } else toast("The live item follows the auction host.", PRIMARY);
            } else if (s_screen == SCREEN_BID_ENTRY) {
                s_bidConfirmSelected = !s_bidConfirmSelected; refreshBidFocus();
            }
            break;
        case Action::Refresh: {
            if (s_screen == SCREEN_ITEM) fetchSelectedItem(true);
            else if (s_screen == SCREEN_NFC_SCAN) s_attemptedCardGeneration = 0;
            else if (s_screen == SCREEN_AUCTION_LIST || s_screen == SCREEN_WIFI_WAIT) {
                AuctionCommand value = command(AuctionCommandType::RefreshList);
                value.offset = s_data->auctions.offset;
                if (request(value)) toast("Refreshing auctions...", PRIMARY);
            }
            break;
        }
        default: break;
    }
}
static void handleInput(const InputEvent& event)
{
    if (event.type == INPUT_BTN_AP_MODE) {
        // AP mode can only be entered by holding SW22 together with Power at startup.
        return;
    }
    if (event.type == INPUT_BTN_CANCEL) { handleAction(Action::Back); return; }
    if (event.type == INPUT_KEYPAD_CHAR && event.keyChar == '*') { handleAction(Action::Backspace); return; }
    if (s_screen == SCREEN_BID_STATUS && !s_pendingRequest) { switchScreen(SCREEN_ITEM); return; }
    if (event.type == INPUT_BTN_NEXT) { handleAction(Action::Next); return; }
    if (event.type == INPUT_BTN_PREV) { handleAction(Action::Previous); return; }
    if (event.type == INPUT_BTN_OK) { handleAction(Action::Confirm); return; }
    if (event.type != INPUT_KEYPAD_CHAR) return;
    char key = event.keyChar;
    if (key == 'D') handleAction(Action::Back);
    else if (key == 'A' || (key == 'B' && s_screen == SCREEN_PIN)) handleAction(Action::Confirm);
    else if (key == '#' && s_screen == SCREEN_PIN) handleAction(Action::Clear);
    else if (key == '#' && s_screen == SCREEN_BID_ENTRY) {
        if (!s_pendingRequest) s_bidConfirmSelected = true;
        handleAction(Action::Confirm);
    } else if (key == '#' || (key == 'C' && s_screen != SCREEN_PIN && s_screen != SCREEN_BID_ENTRY)) handleAction(Action::Refresh);
    else if (key == 'C') handleAction(Action::Clear);
    else if (key == 'B' && s_screen == SCREEN_BID_ENTRY && s_data->tender) handleAction(Action::Digit, '.');
    else if (s_screen == SCREEN_AUCTION_LIST && key == '2') handleAction(Action::Previous);
    else if (s_screen == SCREEN_AUCTION_LIST && key == '8') handleAction(Action::Next);
    else handleAction(Action::Digit, key);
}
static void handleResult(const AuctionResult& result)
{
    if (!s_pendingRequest || result.requestId != s_pendingRequest || result.type != s_pendingType) return;
    s_pendingRequest = 0; clearOverlay();
    switch (result.type) {
        case AuctionCommandType::VerifyPIN:
            memset(s_pin, 0, sizeof(s_pin));
            if (result.success) {
                s_auctionLocked = true;
                s_pinVerified = true;
                NFC_app_hasNewCard(); s_attemptedCardGeneration = 0;
                switchScreen(SCREEN_NFC_SCAN);
            } else { refreshPIN(); text(s_w.note, result.message); }
            break;
        case AuctionCommandType::Authenticate:
            if (result.success && currentCardAuthorized()) fetchSelectedItem();
            else text(s_w.note, result.message);
            break;
        case AuctionCommandType::FetchItem:
            if (!currentCardAuthorized()) { guardCardPresence(); break; }
            switchScreen(SCREEN_ITEM);
            if (!result.success) toast(result.message, DANGER);
            break;
        case AuctionCommandType::PlaceBid:
            s_resultOK = result.success;
            strlcpy(s_resultMessage, result.message, sizeof(s_resultMessage));
            switchScreen(SCREEN_BID_STATUS);
            break;
        case AuctionCommandType::NextAuctions:
        case AuctionCommandType::PrevAuctions:
            if (result.success) {
                s_auctionIndex = result.type == AuctionCommandType::PrevAuctions ? max(0, s_data->auctions.count - 1) : 0;
                s_browsedAuctionId[0] = 0;
            }
            refreshScreen();
            if (!result.success) toast(result.message, DANGER);
            break;
        case AuctionCommandType::RefreshList:
            refreshScreen();
            if (!result.success) toast(result.message, DANGER);
            break;
        default:
            refreshScreen();
            if (!result.success) toast("No other item is available.");
            break;
    }
}

// =========================================================================
// NFC Card Presence Guard (Locks Bidder Screens If Card Is Removed/Swapped)
// =========================================================================

static void guardCardPresence()
{
    if (!s_pinVerified) return;
    bool checking = s_pendingRequest && s_pendingType == AuctionCommandType::Authenticate;
    bool protectedPage = s_screen == SCREEN_ITEM || s_screen == SCREEN_BID_ENTRY ||
        s_screen == SCREEN_BID_STATUS || s_screen == SCREEN_LOADING;
    if (!checking && !protectedPage) return;
    bool matches = checking ? NFC_app_cardMatches(s_expectedCardUid, s_expectedCardGeneration) : currentCardAuthorized();
    if (matches) return;
    // The worker separately rejects queued requests from an older card generation.
    // A bid already sent may finish; its late result cannot reopen this UI.
    s_pendingRequest = 0;
    s_expectedCardGeneration = 0;
    s_expectedCardUid[0] = 0;
    memset(s_amount, 0, sizeof(s_amount));
    switchScreen(SCREEN_NFC_SCAN);
    NFCPresence card;
    NFC_app_getPresence(&card);
    text(s_w.note, card.present ? "Card changed.\nChecking the new card..." : "Card removed.\nScan your NFC card.");
}

// =========================================================================
// Main LVGL Display Task (Processes Snapshots, Inputs, OTA & Animations)
// =========================================================================

void Display_app(void* pvParameters)
{
    if (!s_actions || !s_data) { vTaskDelete(NULL); return; }
    lv_init();
    if (!Display_init()) { vTaskDelete(NULL); return; }
    // LV_TICK_CUSTOM uses millis(); a second ticker must not be registered.
    s_root = box(NULL, 0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, BG);
    s_content = box(s_root, 0, DISPLAY_HEADER_HEIGHT, DISPLAY_WIDTH, DISPLAY_CONTENT_HEIGHT, BG);
    buildHeader(); lv_scr_load(s_root);
    s_toast = box(lv_layer_top(), 14, 43, 212, 43, CARD, 8);
    s_toastText = label(s_toast, 8, 6, 196, "", TEXT, &lv_font_montserrat_12);
    centered(s_toastText); wrap(s_toastText, 31); hidden(s_toast, true);
    switchScreen(SCREEN_BOOT);
    uint32_t bootStarted = millis(), lastHeader = 0, lastRevision = 0, lastHealth = 0;
    bool lowBatteryShown = false;
    AuctionResult deferredResult = {};
    bool hasDeferredResult = false;
    uint32_t observedCardGeneration = 0;
    uint32_t observedAccessDenial = 0;
    while (true) {
        bool gotSnapshot = AuctionAPI_getUISnapshot(s_data);
        if (gotSnapshot && s_data->accessDenialSequence != observedAccessDenial) {
            observedAccessDenial = s_data->accessDenialSequence;
            if (s_pinVerified && s_data->accessDenialMessage[0]) {
                s_pendingRequest = 0;
                s_expectedCardGeneration = 0; s_expectedCardUid[0] = 0;
                memset(s_amount, 0, sizeof(s_amount));
                switchScreen(SCREEN_NFC_SCAN);
                text(s_w.note, s_data->accessDenialMessage);
            }
        }
        if (gotSnapshot && s_data->requiresPIN && s_pinVerified && !s_pendingRequest) {
            s_pinVerified = false;
            s_attemptedCardGeneration = 0; s_expectedCardGeneration = 0; s_expectedCardUid[0] = 0;
            memset(s_pin, 0, sizeof(s_pin)); memset(s_amount, 0, sizeof(s_amount));
            switchScreen(SCREEN_PIN);
            toast("Session expired. Enter PIN again.", DANGER);
        }
        guardCardPresence();
        if (gotSnapshot && s_screen == SCREEN_BID_STATUS && s_data->lastBidRequestId == s_bidRequestId &&
            (s_data->lastBidState == 2 || s_data->lastBidState == 4) &&
            (s_resultOK != (s_data->lastBidState == 2) || strcmp(s_resultMessage, s_data->lastBidMessage))) {
            s_resultOK = s_data->lastBidState == 2;
            strlcpy(s_resultMessage, s_data->lastBidMessage, sizeof(s_resultMessage));
            switchScreen(SCREEN_BID_STATUS);
        }
        if (gotSnapshot && s_data->revision != lastRevision) {
            if (s_screen == SCREEN_AUCTION_LIST && s_browsedAuctionId[0])
                for (int i = 0; i < s_data->auctions.count; ++i)
                    if (!strcmp(s_data->auctions.items[i].id, s_browsedAuctionId)) s_auctionIndex = i;
            lastRevision = s_data->revision; refreshScreen();
        }
        AuctionResult result;
        if (gotSnapshot) {
            if (hasDeferredResult && static_cast<int32_t>(s_data->revision - deferredResult.revision) >= 0) {
                hasDeferredResult = false; handleResult(deferredResult);
            }
            while (!hasDeferredResult && AuctionAPI_readResult(&result)) {
                // A response can arrive after this iteration's snapshot was copied.
                if (static_cast<int32_t>(s_data->revision - result.revision) < 0) {
                    deferredResult = result; hasDeferredResult = true;
                } else handleResult(result);
            }
        }
        InputEvent event;
        while (Input_readEvent(&event, 0)) handleInput(event);
        Action action;
        while (xQueueReceive(s_actions, &action, 0) == pdTRUE) {
            handleAction(action);
        }
        uint32_t now = millis();
        if (s_screen == SCREEN_BOOT && (APMode_app_isRunning() || OTA_app_isActive() ? now - bootStarted >= 2000 : (s_data->listLoaded || now - bootStarted >= 2000)))
            switchScreen(APMode_app_isRunning() ? SCREEN_AP_MODE : OTA_app_isActive() ? SCREEN_OTA : SCREEN_WIFI_WAIT);
        if (s_screen == SCREEN_OTA) {
            refreshOTA();
            if (!OTA_app_isActive()) switchScreen(SCREEN_WIFI_WAIT);
        }
        if (s_screen == SCREEN_WIFI_WAIT) {
            if (WiFi.status() == WL_CONNECTED && s_data->listLoaded) switchScreen(SCREEN_AUCTION_LIST);
            else {
                char connectionNote[100];
                snprintf(connectionNote, sizeof(connectionNote), "%s...\nC Retry", s_data->connectionStatus);
                text(s_w.note, connectionNote);
            }
        }
        NFCPresence card;
        NFC_app_getPresence(&card);
        if (s_screen == SCREEN_NFC_SCAN && card.generation != observedCardGeneration) {
            observedCardGeneration = card.generation;
            if (!card.present) text(s_w.note, "Card removed.\nScan your NFC card.");
        }
        if (s_pinVerified && s_screen == SCREEN_NFC_SCAN && !s_pendingRequest && card.present &&
            card.generation != s_attemptedCardGeneration) {
            AuctionCommand value = command(AuctionCommandType::Authenticate);
            if (value.uid[0] && request(value)) text(s_w.note, "Checking card...\nPlease wait.");
        }
        if (now - lastHeader >= 1000) {
            lastHeader = now; updateHeader();
            if (s_screen == SCREEN_AP_MODE) refreshAP();
            if (Battery_isLowBattery() && !lowBatteryShown && s_screen != SCREEN_BOOT) {
                toast("Battery low. Please charge the device.", DANGER); lowBatteryShown = true;
            }
            if (!Battery_isLowBattery()) lowBatteryShown = false;
        }
        if (s_toastUntil && static_cast<int32_t>(now - s_toastUntil) >= 0) {
            hidden(s_toast, true); s_toastUntil = 0;
        }
        if (now - lastHealth >= 30000) {
            lastHealth = now;
            lv_mem_monitor_t memory;
            lv_mem_monitor(&memory);
            Serial.printf("[DISPLAY] screen=%d heap=%u largest=%u min_heap=%u LVGL free=%u stack watermark=%u api_stack=%u\n",
                static_cast<int>(s_screen), ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getMinFreeHeap(),
                static_cast<unsigned>(memory.free_size),
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(NULL)),
                AuctionAPIAppHandle ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(AuctionAPIAppHandle)) : 0U);
        }
        guardCardPresence();
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(DISPLAY_REFRESH_MS));
    }
}

#endif // !defined(DISPLAY_APP_NATIVE_TEST)
