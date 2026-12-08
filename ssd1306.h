// ssd1306.h - Minimal non-blocking driver for SSD1306 I2C OLED displays
//             (Adafruit 0.96" 128x64 / 0.91" 128x32)
//
// Drawing happens in a framebuffer in RAM (1 bit per pixel). Nothing reaches
// the screen until ssd1306_start_flush(); then each ssd1306_service_flush()
// call sends ONE page (8 pixel rows = `width` bytes, about 3 ms at 400 kHz),
// so the 100 Hz sensor loop is never held up by a full-screen transfer
// (~25 ms for 128x64).
//
// Like the other drivers, this does NOT set up the I2C bus; main() does.
#ifndef SSD1306_H
#define SSD1306_H

#include <stdbool.h>
#include <stdint.h>
#include "hardware/i2c.h"

#define SSD1306_MAX_WIDTH  128
#define SSD1306_MAX_HEIGHT 64

typedef struct {
    i2c_inst_t *i2c;
    uint8_t     width, height, pages;
    uint8_t     address;
    bool        present;
    uint8_t     next_page;
    uint8_t     pages_left;
    uint32_t    failures;
    uint8_t     buffer[SSD1306_MAX_WIDTH * SSD1306_MAX_HEIGHT / 8];
} ssd1306_t;

// Fills in the struct (no I2C traffic).
void ssd1306_setup(ssd1306_t *d, i2c_inst_t *i2c, uint8_t width, uint8_t height);

// Tries `address`, then `alt_address` (0 = none). Sends the start-up
// commands and clears the screen. Returns false if nothing answered.
bool ssd1306_init(ssd1306_t *d, uint8_t address, uint8_t alt_address, bool rotate180);

// ---- Drawing (framebuffer only) ----
void ssd1306_clear(ssd1306_t *d);
void ssd1306_set_pixel(ssd1306_t *d, int x, int y, bool on);
void ssd1306_fill_rect(ssd1306_t *d, int x, int y, int w, int h, bool on);
void ssd1306_draw_rect(ssd1306_t *d, int x, int y, int w, int h);
void ssd1306_draw_hline(ssd1306_t *d, int x, int y, int w);
// Characters are 5x7 pixels drawn 6 apart, times `scale` (1 = 6x8 cell).
void ssd1306_draw_char(ssd1306_t *d, int x, int y, char c, uint8_t scale);
void ssd1306_draw_text(ssd1306_t *d, int x, int y, const char *text, uint8_t scale);
int  ssd1306_text_width(const char *text, uint8_t scale);

// ---- Sending ----
void ssd1306_start_flush(ssd1306_t *d);      // queue every page for sending
bool ssd1306_flushing(const ssd1306_t *d);
void ssd1306_service_flush(ssd1306_t *d);    // send the next queued page (if any)
void ssd1306_flush_blocking(ssd1306_t *d);   // send everything now (start-up only)

// Display on/off (off keeps the picture in the display's memory).
void ssd1306_set_power(ssd1306_t *d, bool on);

#endif
