# AuctionHub Device - FreeRTOS Firmware

Modular FreeRTOS-based firmware for the **AuctionHub Handheld Bidding Device** (ESP32-WROOM-32), following the strict **5-File Architecture Pattern** (`*_hal.h`, `*_driver.h`, `*_driver.cpp`, `*_app.h`, `*_app.cpp`).

---

## 📁 Complete File Structure

```
New 2/
├── platformio.ini               (PlatformIO configuration & dependencies)
├── README.md                    (Hardware documentation & guide)
├── src/
│   └── main.cpp                 (Entry point & multi-core FreeRTOS task launcher)
└── lib/
    ├── Common/                  (Shared RTOS primitives & bus synchronization)
    │   ├── I2CMutex.h           (I2C Mutex declarations: I2C_lock / I2C_unlock)
    │   └── I2CMutex.cpp         (FreeRTOS mutex instance & acquisition logic)
    │
    ├── Power/                   (MOSFET Latch & 2s/3s Power Hold Management)
    │   ├── Power_hal.h          (Power GPIO pins & hold duration constants)
    │   ├── Power_driver.h       (Hardware control function prototypes)
    │   ├── Power_driver.cpp     (Latch logic, arming, 2s ON / 3s OFF routines)
    │   ├── Power_app.h          (FreeRTOS power task header)
    │   └── Power_app.cpp        (Core 1 background power monitor task)
    │
    ├── Buzzer/                  (Audio Melody & Beep Driver via LEDC PWM)
    │   ├── Buzzer_hal.h         (Buzzer pin GPIO 33 & note definitions)
    │   ├── Buzzer_driver.h      (PWM tone driver prototypes)
    │   ├── Buzzer_driver.cpp    (LEDC tone generator & sound effects)
    │   ├── Buzzer_app.h         (FreeRTOS audio task header & command enum)
    │   └── Buzzer_app.cpp       (Core 1 non-blocking sound event queue handler)
    │
    ├── Display/                 (ST7789 240x320 SPI TFT Display)
    │   ├── Display_hal.h        (SPI pins & RGB565 color definitions)
    │   ├── Display_driver.h     (Rendering primitives, auction & item card cards)
    │   ├── Display_driver.cpp   (ST7789 driver with 5x7 ASCII font & UI layout)
    │   ├── Display_app.h        (Display view modes & navigation functions)
    │   └── Display_app.cpp      (Core 1 UI state machine & auto-rotate loop)
    │
    ├── Input/                   (4x4 Keypad & Physical Buttons)
    │   ├── Input_hal.h          (MCP23017 I2C expander & button GPIO pins)
    │   ├── Input_driver.h       (Event types, key matrix & debounce polling)
    │   ├── Input_driver.cpp     (I2C keypad scanning + direct button debouncing)
    │   ├── Input_app.h          (FreeRTOS input task & event queue declarations)
    │   └── Input_app.cpp        (Core 1 scanner task with audio feedback)
    │
    ├── NFC/                     (PN532 RFID / NFC Reader over I2C)
    │   ├── NFC_hal.h            (I2C pins, PN532 address 0x24 & timeout constants)
    │   ├── NFC_driver.h         (NFCEvent model, readCard & printer prototypes)
    │   ├── NFC_driver.cpp       (Adafruit PN532 I2C driver protected with I2CMutex)
    │   ├── NFC_app.h            (FreeRTOS NFC task header & event queue)
    │   └── NFC_app.cpp          (Core 1 card detection task with audio chime)
    │
    ├── WiFi/                    (Wi-Fi Link Manager)
    │   ├── WiFi_hal.h           (SSID, password & connection timeout configs)
    │   ├── WiFi_driver.h        (Station connection driver prototypes)
    │   ├── WiFi_driver.cpp      (ESP32 WiFi station connect & status polling)
    │   ├── WiFi_app.h           (FreeRTOS network manager task header)
    │   └── WiFi_app.cpp         (Core 0 background auto-reconnector task)
    │
    └── AuctionAPI/              (HTTP REST Client for Local Backend)
        ├── AuctionAPI_hal.h     (Host IP 192.168.1.29:4000 & endpoint URIs)
        ├── AuctionAPI_driver.h  (JSON data models for Auctions & Gem Items)
        ├── AuctionAPI_driver.cpp(HTTPClient GET requests & ArduinoJson parsers)
        ├── AuctionAPI_app.h     (FreeRTOS background fetcher task header)
        └── AuctionAPI_app.cpp   (Core 0 periodic & on-demand item fetcher)
```

---

## 🔒 Shared I2C Bus & Mutex Protection

Both the **4x4 Keypad (MCP23017 at `0x20`)** and the **NFC Reader (PN532 at `0x24`)** share the same hardware I2C bus:
* **SDA**: `GPIO 16`
* **SCL**: `GPIO 17`

### Mutex Synchronization Architecture:
- A FreeRTOS mutex (`i2cMutex`) is initialized at system boot via `I2C_mutex_init()`.
- Every I2C transaction in `Input_driver.cpp` acquires the bus via `I2C_lock(pdMS_TO_TICKS(20))`, reads/writes the registers, and immediately calls `I2C_unlock()`.
- Every NFC polling transaction in `NFC_driver.cpp` acquires the bus via `I2C_lock(pdMS_TO_TICKS(50))`, executes `readPassiveTargetID(...)` with a non-blocking 40ms timeout, and immediately calls `I2C_unlock()`.
- This ensures **zero bus collisions**, prevents I2C deadlock, and guarantees that keypad presses are never dropped while NFC cards are scanned.

---

## 🖥️ Screen Views & Navigation Workflow

### View 1: Auction List (`DISPLAY_VIEW_AUCTIONS`)
* Displays auction cards (e.g., `Test 19`, Auction Code `AUC-48C6F9C177`, status `LIVE`, gem lot count, registered bidder count, and entry fee).
* **Auto-Rotation**: Cycles to the next auction automatically every 6 seconds.
* **Manual Navigation**:
  - `SW18` (`KEY_NEXT`, GPIO 27 / right) or Keypad `8`: Next auction card.
  - `SW17` (`KEY_PREV`, GPIO 36 / left) or Keypad `2`: Previous auction card.
* **Enter Auction**:
  - Press `SW20` / `SW21` (`KEY_OK`) or Keypad `A` / `#`: Requests item details from backend and opens **View 2**.

### View 2: Live Item Details (`DISPLAY_VIEW_ITEM_DETAILS`)
* Fetches live data from:
  `GET /api/auctions/:auction_type/:id/current-item`
* Displays:
  - Header: Auction Name (e.g., `Test 19`) & Wi-Fi indicator
  - Item Name (e.g., `Royal Blue Sapphire 2.4ct`)
  - Status badge (e.g., `STATUS: active`)
  - Current Price (highlighted in gold, e.g., `$1,250.00`)
  - Starting Price, Total Bids count, and Active Bidders count
  - Minimum Bid Increment (e.g., `+$50.00`)
* **Actions**:
  - `SW19` (`KEY_CANCEL`) or Keypad `D` / `*`: Returns to **View 1 (Auction List)**.
  - `SW20` / `SW21` (`KEY_OK`) or Keypad `A` / `#`: Refreshes live item details from the server.

---

## ⌨️ Hardware Pinout & Keypad Matrix

### Physical Buttons (Active LOW, ESP32 GPIOs)
| Label | GPIO | Description | Function |
|---|---|---|---|
| `SW17` | GPIO 36 | `KEY_PREV` | Previous auction card / Left |
| `SW18` | GPIO 27 | `KEY_NEXT` | Next auction card / Right |
| `SW20` | GPIO 35 | `KEY_OK_1` | Select / Enter auction / Refresh item |
| `SW21` | GPIO 32 | `KEY_OK_2` | Select / Enter auction / Refresh item |
| `SW19` | GPIO 25 | `KEY_CANCEL` | Back to auction list |
| `SW22` | GPIO 34 | `KEY_AP_MODE` | Wi-Fi setup / AP Mode |

### 4x4 Matrix Keypad (via MCP23017 at `0x20`)
* **I2C Bus**: SDA `GPIO 16`, SCL `GPIO 17`
* **Keypad Matrix Mapping**:
  ```
  [ A ]  -> Enter Auction / Refresh Item
  [ 1 ]  [ 2 ] (Up/Prev)   [ 3 ]
  [ B ]  [ 4 ]             [ 5 ]             [ 6 ]
  [ C ]  [ 7 ]             [ 8 ] (Down/Next) [ 9 ]
  [ D ] (Back/Cancel)      [ * ] (Back)      [ 0 ]   [ # ] (Enter/Refresh)
  ```

---

## ⚡ Power Management & Buzzer
* **Power ON**: Hold power button (`LATCH_ISR_PIN` 14) for 2 seconds. The MOSFET latch (`LATCH_ON_PIN` 4) locks power ON and plays an ascending boot chime (C5 $\rightarrow$ E5 $\rightarrow$ G5).
* **Power OFF**: Hold power button for 3 seconds during runtime. Plays descending shutdown tone, turns off backlight and peripherals, drops latch `LOW`, and remains safely unlatched.
* **Key Click & NFC Chime**: Every button press and valid NFC card tap triggers immediate acoustic feedback on the buzzer.
