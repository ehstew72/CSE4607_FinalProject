// Ssd1306.h - Minimal non-blocking driver for SSD1306 I2C OLED displays
//             (Adafruit 0.96" 128x64 / 0.91" 128x32)
//
// Drawing happens in a framebuffer in RAM (1 bit per pixel). Nothing reaches
// the screen until startFlush(); then each serviceFlush() call sends ONE page
// (8 pixel rows = `width` bytes, about 3 ms at 400 kHz), so the 100 Hz sensor
// loop is never held up by a full-screen transfer (~25 ms for 128x64).
//
// Like the other drivers, this does NOT set up the I2C bus; main() does.
#pragma once

#include <stdint.h>
#include "hardware/i2c.h"

class Ssd1306 {
public:
    static constexpr uint8_t MAX_WIDTH  = 128;
    static constexpr uint8_t MAX_HEIGHT = 64;

    Ssd1306(i2c_inst_t *i2c, uint8_t width = 128, uint8_t height = 64);

    // Tries `address`, then `altAddress` (0 = none). Sends the start-up
    // commands and clears the screen. Returns false if nothing answered.
    bool init(uint8_t address, uint8_t altAddress, bool rotate180);

    bool    present() const { return present_; }
    uint8_t address() const { return address_; }
    uint8_t width()   const { return width_; }
    uint8_t height()  const { return height_; }

    // ---- Drawing (framebuffer only) ----
    void clear();
    void setPixel(int x, int y, bool on = true);
    void fillRect(int x, int y, int w, int h, bool on = true);
    void drawRect(int x, int y, int w, int h);
    void drawHLine(int x, int y, int w);
    // Characters are 5x7 pixels drawn 6 apart, times `scale` (1 = 6x8 cell).
    void drawChar(int x, int y, char c, uint8_t scale = 1);
    void drawText(int x, int y, const char *text, uint8_t scale = 1);
    static int textWidth(const char *text, uint8_t scale = 1);

    // ---- Sending ----
    void startFlush();                    // queue every page for sending
    bool flushing() const { return pagesLeft_ != 0; }
    void serviceFlush();                  // send the next queued page (if any)
    void flushBlocking();                 // send everything now (start-up only)

    // Display on/off (off keeps the picture in the display's memory).
    void setPower(bool on);

    uint32_t failureCount() const { return failures_; }

private:
    bool command(const uint8_t *cmds, uint8_t count);
    bool sendPage(uint8_t page);

    i2c_inst_t *i2c_;
    uint8_t     width_, height_, pages_;
    uint8_t     address_;
    bool        present_;
    uint8_t     nextPage_;
    uint8_t     pagesLeft_;
    uint32_t    failures_;
    uint8_t     buffer_[MAX_WIDTH * MAX_HEIGHT / 8];
};
