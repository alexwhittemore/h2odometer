// Minimal SSD1306 128x64 OLED driver (I2C) for development mode.
//
// The panel is dark in normal operation; it is powered up only while the sensor
// is awake in development mode (to show the firmware version, the live field
// reading, battery and the Wi-Fi address). Text is a fixed 5x7 font laid out on
// 8-pixel pages, which is all the dev screen needs.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Bring up the I2C bus (GPIO17/18), pulse the reset line (GPIO21) and init the
// panel. Returns false if the panel did not ACK. Safe to call once per dev run.
bool oled_init(void);

// Clear the in-RAM framebuffer (does not touch the panel until oled_display()).
void oled_clear(void);
void oled_pixel(unsigned column, unsigned row);

// Draw a NUL-terminated string into the framebuffer at pixel column `col` on
// text page `page` (0..7, each 8 px tall). Clipped at the right/bottom edges.
void oled_text(uint8_t col, uint8_t page, const char *s);

// Push the framebuffer to the panel.
void oled_display(void);

// Blank the panel, release the I2C bus and reset line.
void oled_off(void);

#ifdef __cplusplus
}
#endif
