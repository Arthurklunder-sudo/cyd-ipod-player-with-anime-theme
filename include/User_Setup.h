#pragma once
// CYD 2USB (ESP32-2432S028R-style) display setup.
// The 2USB revision commonly uses an ST7789 panel.
#define ST7789_DRIVER
#define TFT_WIDTH  240
#define TFT_HEIGHT 320
#define TFT_MISO  12
#define TFT_MOSI  13
#define TFT_SCLK  14
#define TFT_CS    15
#define TFT_DC     2
#define TFT_RST   -1
#define TFT_BL    21
#define TFT_BACKLIGHT_ON HIGH
#define TFT_RGB_ORDER TFT_BGR
#define TFT_INVERSION_ON
#define SPI_FREQUENCY  40000000
#define SPI_READ_FREQUENCY 16000000
// Use the ESP32 Arduino core's default SPI host; forcing HSPI_HOST
// breaks compilation with newer ESP32 Arduino cores.
