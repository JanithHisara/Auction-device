# AuctionHub LVGL display migration

The display uses the original firmware at
`C:/Janith/Auction hub/AuxtionHub_Device` as its visual reference. The five core
Display files remain in `lib/Display`; the original RGB565 logo is the additional
`Display_assets.h` resource. The old project was read without modifying it.

## Module responsibilities

| File/module | Responsibility |
| --- | --- |
| `Display_hal.h` | 240x320 geometry, 40-pixel header, GPIO assignments and SPI frequency |
| `Display_driver.h/.cpp` | Checked internal-RAM draw-buffer allocation, TFT setup and synchronous RGB565 SPI flushes |
| `Display_app.h/.cpp` | Private LVGL objects, screen state, keypad navigation, popups and public queued commands |
| `Display_assets.h` | Original 240x80 logo in flash |
| `include/lv_conf.h` | Existing LVGL 8 configuration, fonts and 48 KiB object heap |
| `AuctionAPI_app.h/.cpp` | Network command worker, copied snapshots and request-tagged results |
| `AuctionAPI_driver.h/.cpp` | HTTPS client and connection reuse, HTTP parsing, server PIN verification, bid submission and bounded SSE input |
| `Input_app.cpp` / `Input_driver.cpp` | One queued input event per debounced press; screen-dependent behavior belongs to Display |
| `WiFi_app.cpp` | Asynchronous SNTP initialization for Asia/Colombo |

## Screen flow

Startup logo -> Wi-Fi / auction loading -> auction card -> four-digit PIN ->
registered NFC card -> item view -> bid confirmation -> bid result.

The original dark palette, rounded auction card, item tiles, four PIN boxes and
modal loading/bid presentation are retained. The header is outside the 280-pixel
content area. The item details card and PLACE BID button occupy separate bounds.
The left tile previews the previous item and the right tile previews the next
item; the current item is shown in the details card below. Tender browsing
preserves the API array order, matching the website's creation-time sequence,
and retains the selected item by ID across refreshes. Tender navigation is
circular: the first cached item previews the last item on the left, and the
last cached item previews the first on the right. PREV and NEXT follow those
previews, wrapping in both directions. A single-item list previews that same
item in both tiles. Live auctions follow the host's active lot.
Bid confirmation uses a green CONFIRM button and a red CANCEL button; a white
border marks the selected action.

## Controls

| Screen | Controls |
| --- | --- |
| Auction card | Physical PREV/NEXT or keypad 2/8 browse; OK or A selects; C or # refreshes |
| PIN | Digits enter four characters; A, B, # or OK verifies; C clears; D, * or BACK cancels |
| NFC | Present a registered card; C retries authentication; D, * or BACK cancels |
| Item | PREV/NEXT browse tender lots; the live lot follows the host; A or OK opens bidding; C/# refresh |
| Tender bid popup | Digits enter amount; * decimal; B deletes; C clears; A/# or OK confirms |
| Bid popup | PREV/NEXT selects CANCEL or CONFIRM; D/BACK cancels; # selects CONFIRM directly |
| Bid result | Any keypad/navigation key closes; SW22 opens setup |
| Wi-Fi setup | SW22 opens the existing AP service; D, * or BACK returns to auctions |

Input is processed once. Holding OK cannot repeatedly open, confirm and dismiss
a bid. A bid already being sent must finish before navigation resumes; the UI
does not imply that cancelling a dialog can undo an HTTP request.

Physical direction mapping matches the old firmware's button constructors:
right / NEXT is GPIO 27 (`btnRight(BTN4)`), and left / PREVIOUS is GPIO 36
(`btnLeft(BTN3)`). The old comments described these pins in reverse. Changing
these input assignments does not change the item sequence or circular previews.

## Concurrency and data handling

- Display is the only task that calls LVGL. Its loop uses `millis()` through
  `LV_TICK_CUSTOM`; there is no second LVGL ticker or blocking popup delay.
- Authentication, PIN verification, item refresh and bidding run in the network
  worker. Mutex-protected snapshots are copied without holding the mutex during
  network requests.
- Results carry request IDs and snapshot revisions. Responses to cancelled
  requests are ignored, and a result cannot be applied to an older snapshot.
- PIN checking uses `/api/device/verify-auction-password`; auction passwords are
  not downloaded or compared locally.
- A confirmation captures the lot ID and displayed amount. The worker refreshes
  and checks them before submitting. The backend remains authoritative and the
  result displays the amount it actually accepted.
- Tender `PLACE BID` and `UPDATE BID` open a fresh, empty amount entry each time.
  Enter the replacement amount and confirm to submit it; the item card continues
  to show the last accepted `My bid`. B deletes a digit and C clears the entry.
- SSE invalidates the item model; HTTP refreshes reconcile prices, status and
  the next lot. Fragmented SSE input is bounded and does not wait for more bytes.
- The existing capacities remain five auction cards and ten tender lots. The UI
  distinguishes the available entries from the server's total. Long text is
  bounded and scrolls or wraps within its container.
- The item response does not include a user-specific historical bid. On loading
  an item, the worker also reads its saved bids and matches the authenticated
  owner's user ID. `My bid` is restored after leaving/reopening an auction for
  all three auction types. Multiple bids from that user show their highest
  accepted amount; a tender update shows its saved replacement amount.
  Current-item bid history is reconciled every 10 seconds. A failed lookup keeps
  any confirmed cached value; an unknown or absent bid displays `--`, never a
  fabricated zero or another bidder's amount. Currency is shown only if supplied.
- Dates use the backend's UTC ISO fields and display Colombo time. The header
  clock shows a placeholder until SNTP has set the system clock.

## AWS HTTPS backend

The device connects to `https://16.4.84.189.sslip.io` through Caddy. All six
API call sites use `AUCTION_SERVER_HOST` and the TLS mode in
`lib/AuctionAPI/AuctionAPI_hal.h`. There is no separate port setting;
HTTPClient derives the standard HTTPS port from the scheme. Caddy forwards `/api/*`
internally to Express; the device does not connect to the frontend or database
ports. Configure the hostname alone, without `https://` or an API path.
Only the hostname is needed for AWS. For local development, a nonstandard port
can be part of the host string, for example `192.168.1.13:4000` with HTTPS off.

API request objects share one verified TLS connection, retaining HTTP/1.1
keep-alive between fully consumed responses. Each request has fresh headers
and response state. Unread or truncated bodies close the connection before the
next request. This avoids a full TLS handshake for each PIN, NFC, item, saved-bid
or submission request. A lost connection still requires a fresh handshake.
The shared client is used exclusively by the network worker.

`AUCTION_ENABLE_SSE` is off for the deployed backend, whose stream endpoint
requires authentication unavailable to the device's NFC-header requests.
Item updates use the existing two-second HTTP polling path. Repeated stream
handshakes therefore do not hold up queued user requests. SSE can be enabled
after the server provides compatible device authentication.

TLS verifies the hostname and certificate chain against the embedded Mozilla
CA bundle in `certificates/x509_crt_bundle.bin`. SNTP must set the clock before
requests start; Serial reports when HTTPS is waiting for the clock. The CA
bundle is embedded in firmware, so no filesystem upload is needed. See
`certificates/README.md` for refresh instructions. To return to local HTTP,
set `AUCTION_USE_HTTPS` to 0 and set the host to `192.168.1.13:4000`.

The network worker runs at `tskIDLE_PRIORITY` on CPU 0. This lets the watched
idle task share processor time during TLS cryptography in the installed
Arduino-ESP32 library. The worker also blocks for one tick every iteration,
including when commands are queued or a branch skips background work. Failed
auction-list requests wait the configured poll interval after completion before
retrying. Serial logs show request start, HTTP result, elapsed time, free heap,
and the worker's stack watermark. The task watchdog remains enabled. Validate
boot, Wi-Fi reconnection and HTTPS requests on hardware; host mocks cannot
establish actual FreeRTOS idle-task scheduling during a TLS handshake.
TLS handshakes allow up to 30 seconds while cryptography shares CPU time with
IDLE. `[TLS]` logs report connection start, verified success, or the underlying
TLS error and elapsed time, instead of only the generic HTTP `-1` result.

## I2C scheduling and card presence

Card UIDs use an unsigned decimal string for the presence cache, authentication,
and bid requests, using the original firmware's byte-order convention. The first
UID byte is the least significant: raw `E9:4B:6A:E7` becomes `3882503145`. Four-byte
and seven-byte UIDs are converted in full with a 64-bit unsigned accumulator;
there are no hex letters, separators, or leading-zero padding in the API value.
Serial output at 115200 baud prints both the decimal ID and raw UID bytes on
insertion or UID changes. This allows comparison with the registration reader
without guessing its byte order or substituting a different card number.

| Device/task | Timing and access |
| --- | --- |
| GPIO buttons | Polled every 5 ms, 50 ms debounce, input task priority 3 |
| MCP23017 keypad | Matrix scanned every 10 ms; priority mutex acquisition waits at most 2 ms |
| PN532 | Full detection starts every 750 ms; ACK/RDY/response stages use brief, non-waiting background bus locks |
| MAX17048 | Sampled every 5 seconds; individual register transfers use non-waiting background locks |

NFC waits between command stages without holding the I2C mutex. Pending keypad
requests prevent background tasks from acquiring the bus; physical GPIO buttons
are checked before any keypad bus access. The bus remains at 100 kHz, with a
20 ms Wire transfer timeout for hardware faults. These settings prioritize input
but are not fixed per-device time slots or measured end-to-end latency bounds.

The PN532 uses I2C RDY polling, not GPIO 33, which belongs to the buzzer. Full
card checks are slower than keypad scans. Each check stages RF off, 20 ms settle,
RF on, 10 ms settle, then UID detection, all without holding the bus while waiting.
This restarts the card's RF session before rediscovery. InListPassiveTarget leaves
the last card selected, and an ordinary REQA need not rediscover a selected card;
see the [PN532 user manual, sections 7.3.1 and 7.3.5](https://www.nxp.com/docs/en/user-guide/141520.pdf).
A matching UID only refreshes the cached presence timestamp: it does not publish
a new event, restart authentication, or reload the items. A valid zero-target
response immediately clears the cached UID and returns to scanning. A different
UID starts authentication and item loading for that card. Reader timeouts,
invalid frames, pending commands and skipped bus access do not mean a null UID.
Errors trigger reader recovery after 100 ms while preserving the check schedule;
if successful reads stop, presence expires after 1.8 seconds and access is cleared.
Removal detection therefore follows the scan cadence rather than occurring
instantaneously.

Item views and bid dialogs require the current card's authenticated UID and
presence generation. Removal or replacement returns to the NFC screen; a new
card is authenticated and receives its own identity/response. Re-inserting the
same UID after a detected removal also requires authentication. Authentication is
attempted once per card presence generation. A denied or failed request remains
on the scan screen until a card change/reinsertion or an explicit C retry, avoiding
an automatic authentication loop for the same card. HTTP responses
and queued commands for an older presence generation cannot grant access or
submit a new bid. A request already sent to the server may still finish.

Battery samples are published to the length-one queue only when telemetry
changes. The display consumes new queue entries into its own last-valid cache.
An empty queue, unchanged reading, or skipped/failed I2C sample retains the
displayed number; incomplete samples never replace it with zero.

Host regression checks are documented in `tests/host_i2c/README.md`.

## Verification

Build with `pio run -e esp32dev`. Build success establishes compilation, linkage
and partition fit; it does not establish physical rendering or backend behavior.

After flashing, verify these cases on the actual 240x320 panel:

1. Logo, RGB colors, orientation and all four screen edges are correct.
2. Header text does not overlap cards. Long names and large prices stay bounded.
3. Empty lists and missing active lots render an explicit empty state.
4. A wrong PIN stays on PIN entry; a correct PIN proceeds to NFC.
5. Unknown/inactive cards show an error; a valid card loads the selected auction.
6. Cancelling during PIN, NFC or item loading ignores late responses.
7. Live and tender bid dialogs use the correct amount and controls. Check accepted
   and rejected bids, changed lots/prices, closed auctions and changed NFC cards.
8. Holding a button produces one action. Rapid navigation does not duplicate bids.
9. Disconnect the router or backend during each loading stage. The display loop
   should remain animated and cancellation should still work.
10. Open/close AP mode, test low-battery indication, and cycle screens repeatedly.

Every 30 seconds the display logs ESP heap availability, LVGL free memory and its
task stack watermark. Use these during an on-device soak test to identify a leak
or insufficient stack. Physical rendering and end-to-end interaction still need
this hardware validation.

Pre-migration copies of edited existing files are under
`.pio/lvgl-migration-backup` in this workspace. This directory is ignored by the
project's existing `.gitignore`.
