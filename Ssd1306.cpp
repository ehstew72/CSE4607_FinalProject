// Ssd1306.cpp - Minimal non-blocking driver for SSD1306 I2C OLED displays
#include "Ssd1306.h"

#include <string.h>
#include "Font5x7.h"

// Every I2C transfer to the SSD1306 starts with a control byte:
static constexpr uint8_t CTRL_COMMANDS = 0x00;   // the rest are commands
static constexpr uint8_t CTRL_DATA     = 0x40;   // the rest are pixel data

// Generous limit for one transfer (a 129-byte page takes ~3 ms at 400 kHz).
// It only matters if the bus is faulty; it keeps a wiring problem from
// freezing the program.
static constexpr uint32_t I2C_TIMEOUT_US = 10000;

Ssd1306::Ssd1306(i2c_inst_t *i2c, uint8_t width, uint8_t height)
    : i2c_(i2c),
      width_(width > MAX_WIDTH ? MAX_WIDTH : width),
      height_(height > MAX_HEIGHT ? MAX_HEIGHT : height),
      pages_(0), address_(0), present_(false), nextPage_(0), pagesLeft_(0), failures_(0)
{
    pages_ = height_ / 8;
    memset(buffer_, 0, sizeof(buffer_));
}

bool Ssd1306::command(const uint8_t *cmds, uint8_t count)
{
    uint8_t packet[1 + 16];
    if (count > 16)
        return false;
    packet[0] = CTRL_COMMANDS;
    memcpy(packet + 1, cmds, count);
    int n = i2c_write_timeout_us(i2c_, address_, packet, 1 + count, false, I2C_TIMEOUT_US);
    if (n != 1 + count) {
        failures_++;
        return false;
    }
    return true;
}

bool Ssd1306::init(uint8_t address, uint8_t altAddress, bool rotate180)
{
    // Find the display by WRITING a no-op command (0xE3). Some SSD1306 boards
    // do not answer I2C reads, so a read-based check can miss a display that
    // is wired correctly; every SSD1306 accepts this write.
    const uint8_t nop[2] = { CTRL_COMMANDS, 0xE3 };
    const uint8_t candidates[2] = { address, altAddress };
    present_ = false;
    for (uint8_t i = 0; i < 2 && !present_; i++) {
        if (candidates[i] == 0)
            continue;
        if (i2c_write_timeout_us(i2c_, candidates[i], nop, 2, false, 2000) == 2) {
            address_ = candidates[i];
            present_ = true;
        }
    }
    if (!present_)
        return false;

    // Standard SSD1306 start-up sequence (datasheet / Adafruit application note).
    const bool tall = (height_ > 32);
    const uint8_t seq1[] = {
        0xAE,                         // display off while configuring
        0xD5, 0x80,                   // clock divide / oscillator
        0xA8, (uint8_t)(height_ - 1), // multiplex ratio = number of rows
        0xD3, 0x00,                   // display offset 0
        0x40,                         // start line 0
        0x8D, 0x14,                   // charge pump ON (runs from 3.3 V)
        0x20, 0x00,                   // horizontal addressing mode
    };
    const uint8_t seq2[] = {
        (uint8_t)(rotate180 ? 0xA0 : 0xA1),   // column order (mirror left/right)
        (uint8_t)(rotate180 ? 0xC0 : 0xC8),   // row order (mirror top/bottom)
        0xDA, (uint8_t)(tall ? 0x12 : 0x02),  // COM pin layout for this panel height
        0x81, (uint8_t)(tall ? 0xCF : 0x8F),  // contrast
        0xD9, 0xF1,                   // pre-charge period
        0xDB, 0x40,                   // VCOMH level
        0xA4,                         // show RAM contents
        0xA6,                         // normal (not inverted)
        0x2E,                         // no scrolling
        0xAF,                         // display ON
    };
    if (!command(seq1, sizeof(seq1)) || !command(seq2, sizeof(seq2))) {
        present_ = false;
        return false;
    }

    clear();
    flushBlocking();
    return true;
}

// ---- Drawing --------------------------------------------------------------

void Ssd1306::clear()
{
    memset(buffer_, 0, sizeof(buffer_));
}

void Ssd1306::setPixel(int x, int y, bool on)
{
    if (x < 0 || y < 0 || x >= width_ || y >= height_)
        return;
    // Byte = column x in page y/8; bit = row within that page (bit 0 = top).
    uint8_t &b = buffer_[(y / 8) * width_ + x];
    uint8_t mask = (uint8_t)(1u << (y & 7));
    b = on ? (uint8_t)(b | mask) : (uint8_t)(b & ~mask);
}

void Ssd1306::fillRect(int x, int y, int w, int h, bool on)
{
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            setPixel(xx, yy, on);
}

void Ssd1306::drawHLine(int x, int y, int w)
{
    for (int xx = x; xx < x + w; xx++)
        setPixel(xx, y);
}

void Ssd1306::drawRect(int x, int y, int w, int h)
{
    drawHLine(x, y, w);
    drawHLine(x, y + h - 1, w);
    for (int yy = y; yy < y + h; yy++) {
        setPixel(x, yy);
        setPixel(x + w - 1, yy);
    }
}

void Ssd1306::drawChar(int x, int y, char c, uint8_t scale)
{
    if (scale == 0)
        scale = 1;
    if ((uint8_t)c < FONT_FIRST_CHAR || (uint8_t)c > FONT_LAST_CHAR)
        c = '?';
    const uint8_t *glyph = FONT5X7[(uint8_t)c - FONT_FIRST_CHAR];
    for (uint8_t col = 0; col < FONT_WIDTH; col++) {
        for (uint8_t row = 0; row < FONT_HEIGHT; row++) {
            if (glyph[col] & (1u << row))
                fillRect(x + col * scale, y + row * scale, scale, scale);
        }
    }
}

void Ssd1306::drawText(int x, int y, const char *text, uint8_t scale)
{
    if (scale == 0)
        scale = 1;
    for (; *text; text++, x += 6 * scale)
        drawChar(x, y, *text, scale);
}

int Ssd1306::textWidth(const char *text, uint8_t scale)
{
    int n = (int)strlen(text);
    return n == 0 ? 0 : n * 6 * scale - scale;   // no gap after the last character
}

// ---- Sending ----------------------------------------------------------------

bool Ssd1306::sendPage(uint8_t page)
{
    // Point the display's write cursor at this page, all columns ...
    const uint8_t window[] = { 0x21, 0, (uint8_t)(width_ - 1), 0x22, page, page };
    if (!command(window, sizeof(window)))
        return false;

    // ... then send the page's pixels in one transfer.
    uint8_t packet[1 + MAX_WIDTH];
    packet[0] = CTRL_DATA;
    memcpy(packet + 1, &buffer_[page * width_], width_);
    int n = i2c_write_timeout_us(i2c_, address_, packet, 1 + width_, false, I2C_TIMEOUT_US);
    if (n != 1 + width_) {
        failures_++;
        return false;
    }
    return true;
}

void Ssd1306::startFlush()
{
    if (!present_)
        return;
    nextPage_  = 0;
    pagesLeft_ = pages_;
}

void Ssd1306::serviceFlush()
{
    if (pagesLeft_ == 0)
        return;
    if (!sendPage(nextPage_)) {
        pagesLeft_ = 0;             // give up on this frame; the next one retries
        return;
    }
    nextPage_++;
    pagesLeft_--;
}

void Ssd1306::flushBlocking()
{
    startFlush();
    while (flushing())
        serviceFlush();
}

void Ssd1306::setPower(bool on)
{
    if (!present_)
        return;
    const uint8_t cmd = on ? 0xAF : 0xAE;
    command(&cmd, 1);
}
