#include "Display_driver.h"
#include <SPI.h>
#include <lvgl.h>
#include <esp_heap_caps.h>

// =========================================================================
// Module-private state
// =========================================================================

// Raw pixel row buffer for LVGL: DISPLAY_WIDTH * DISPLAY_LVGL_BUF_LINES pixels.
// lv_color_t is 16-bit (RGB565) by default in LVGL 8.x when
// LV_COLOR_DEPTH == 16 (the usual ESP32 setting).
// ESP32 has a tighter limit on static DRAM than on the total internal heap.
static lv_color_t* s_lvglBuf = nullptr;

static lv_disp_draw_buf_t s_drawBuf;
static lv_disp_drv_t      s_dispDrv;

// =========================================================================
// Raw SPI write helpers (no library dependency — direct register writes)
// =========================================================================

static inline void s_writeCmd(uint8_t cmd)
{
    digitalWrite(DISPLAY_SPI_DC, LOW);
    digitalWrite(DISPLAY_SPI_CS, LOW);
    SPI.transfer(cmd);
    digitalWrite(DISPLAY_SPI_CS, HIGH);
}

static inline void s_writeData(uint8_t data)
{
    digitalWrite(DISPLAY_SPI_DC, HIGH);
    digitalWrite(DISPLAY_SPI_CS, LOW);
    SPI.transfer(data);
    digitalWrite(DISPLAY_SPI_CS, HIGH);
}

static void s_setWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    // Column address set
    s_writeCmd(0x2A);
    s_writeData(x0 >> 8); s_writeData(x0 & 0xFF);
    s_writeData(x1 >> 8); s_writeData(x1 & 0xFF);

    // Row address set
    s_writeCmd(0x2B);
    s_writeData(y0 >> 8); s_writeData(y0 & 0xFF);
    s_writeData(y1 >> 8); s_writeData(y1 & 0xFF);

    // Memory write
    s_writeCmd(0x2C);
}

// =========================================================================
// Portrait panel initialization, matching the original 240x320 firmware.
// =========================================================================

static void s_tftHWInit()
{
    // Hardware reset
    digitalWrite(DISPLAY_SPI_RST, LOW);
    delay(50);
    digitalWrite(DISPLAY_SPI_RST, HIGH);
    delay(120);

    s_writeCmd(0x11); // Sleep out
    delay(120);

    // Interface pixel format — 16-bit RGB565 (matches old device firmware)
    s_writeCmd(0x3A);
    s_writeData(0x55);

    // Memory Data Access Control: 0x00 = Portrait (240x320)
    s_writeCmd(0x36);
    s_writeData(0x00);

    s_writeCmd(0x29); // Display ON
    delay(20);
}

// =========================================================================
// LVGL flush callback
// =========================================================================

void Display_flushCB(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* color_p)
{
    uint16_t w = (uint16_t)(area->x2 - area->x1 + 1);
    uint16_t h = (uint16_t)(area->y2 - area->y1 + 1);
    uint32_t pixelCount = (uint32_t)w * h;

    SPI.beginTransaction(SPISettings(DISPLAY_SPI_FREQUENCY, MSBFIRST, SPI_MODE0));
    s_setWindow((uint16_t)area->x1, (uint16_t)area->y1,
                (uint16_t)area->x2, (uint16_t)area->y2);

    // Push raw RGB565 words to the panel via SPI burst
    digitalWrite(DISPLAY_SPI_DC, HIGH);
    digitalWrite(DISPLAY_SPI_CS, LOW);

    // Arduino-ESP32 writePixels sends native RGB565 words MSB first in FIFO bursts.
    // The call is synchronous, so LVGL may reuse its buffer after it returns.
    static_assert(LV_COLOR_DEPTH == 16 && LV_COLOR_16_SWAP == 0, "Display requires native RGB565 pixels");
    SPI.writePixels(color_p, pixelCount * sizeof(lv_color_t));

    digitalWrite(DISPLAY_SPI_CS, HIGH);
    SPI.endTransaction();
    lv_disp_flush_ready(drv);
}

// =========================================================================
// Public API
// =========================================================================

bool Display_init()
{
    if (!s_lvglBuf) {
        s_lvglBuf = static_cast<lv_color_t*>(heap_caps_malloc(
            sizeof(lv_color_t) * DISPLAY_WIDTH * DISPLAY_LVGL_BUF_LINES,
            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
    if (!s_lvglBuf) {
        Serial.println("[DISPLAY_DRIVER] Cannot allocate LVGL draw buffer.");
        return false;
    }
    // ---- GPIO setup ----
    pinMode(DISPLAY_SPI_CS,  OUTPUT); digitalWrite(DISPLAY_SPI_CS,  HIGH);
    pinMode(DISPLAY_SPI_DC,  OUTPUT); digitalWrite(DISPLAY_SPI_DC,  HIGH);
    pinMode(DISPLAY_SPI_RST, OUTPUT); digitalWrite(DISPLAY_SPI_RST, HIGH);

    // ---- SPI bus ----
    SPI.begin(DISPLAY_SPI_SCLK, -1 /* MISO unused */, DISPLAY_SPI_MOSI, DISPLAY_SPI_CS);
    SPI.setFrequency(DISPLAY_SPI_FREQUENCY);
    SPI.setBitOrder(MSBFIRST);
    SPI.setDataMode(SPI_MODE0);

    // ---- Panel hardware init ----
    s_tftHWInit();

    // ---- LVGL draw buffer ----
    lv_disp_draw_buf_init(&s_drawBuf,
                          s_lvglBuf,
                          NULL, // single-buffer mode
                          DISPLAY_WIDTH * DISPLAY_LVGL_BUF_LINES);

    // ---- LVGL display driver ----
    lv_disp_drv_init(&s_dispDrv);
    s_dispDrv.hor_res  = DISPLAY_WIDTH;
    s_dispDrv.ver_res  = DISPLAY_HEIGHT;
    s_dispDrv.flush_cb = Display_flushCB;
    s_dispDrv.draw_buf = &s_drawBuf;
    lv_disp_drv_register(&s_dispDrv);

    Serial.println("[DISPLAY_DRIVER] ST7735/ST7789 TFT initialised, LVGL driver registered.");
    Serial.flush();
    return true;
}

