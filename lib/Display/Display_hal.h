#ifndef DISPLAY_HAL_H
#define DISPLAY_HAL_H

// =========================================================================
// Display Hardware Pin Definitions (ST7735 / ST7789 SPI TFT)
// =========================================================================
// NOTE: LCD_BACKLIGHT_PIN (GPIO 2) is managed exclusively by the Power module.
//       The Display module must NOT touch GPIO 2.

#define DISPLAY_SPI_MOSI        23  // SPI Master Out Slave In
#define DISPLAY_SPI_SCLK        18  // SPI Clock
#define DISPLAY_SPI_CS           5  // Chip Select (Active LOW)
#define DISPLAY_SPI_DC          21  // Data / Command select
#define DISPLAY_SPI_RST         22  // Hardware Reset (Active LOW)

// =========================================================================
// Display Geometry (240x320 Portrait, matching the hardware panel & old firmware)
// =========================================================================

#define DISPLAY_WIDTH           240 // Horizontal resolution (portrait)
#define DISPLAY_HEIGHT          320 // Vertical resolution (portrait)
#define DISPLAY_HEADER_HEIGHT    40
#define DISPLAY_CONTENT_HEIGHT  (DISPLAY_HEIGHT - DISPLAY_HEADER_HEIGHT)
#define DISPLAY_SPI_FREQUENCY    40000000

// =========================================================================
// LVGL Tuning
// =========================================================================

#define DISPLAY_LVGL_BUF_LINES   20 // Number of lines in LVGL draw buffer (240 * 20 px)
#define DISPLAY_REFRESH_MS       20 // LVGL timer handler call interval (ms)

#endif // DISPLAY_HAL_H
