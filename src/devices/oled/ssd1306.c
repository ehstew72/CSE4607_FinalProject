// ssd1306.c - Minimal non-blocking driver for SSD1306 I2C OLED displays
#include "ssd1306.h"

#include <string.h>
#include "font5x7.h"

// Every I2C transfer to the SSD1306 starts with a control byte:
#define CTRL_COMMANDS 0x00   // the rest are commands
#define CTRL_DATA     0x40   // the rest are pixel data

// Generous limit for one transfer (a 129-byte page takes ~3 ms at 400 kHz).
// It only matters if the bus is faulty; it keeps a wiring problem from
// freezing the program.
#define I2C_TIMEOUT_US 10000

void ssd1306_setup(ssd1306_t *d, i2c_inst_t *i2c, uint8_t width, uint8_t height)
{
    d->i2c        = i2c;
    d->width      = width  > SSD1306_MAX_WIDTH  ? SSD1306_MAX_WIDTH  : width;
    d->height     = height > SSD1306_MAX_HEIGHT ? SSD1306_MAX_HEIGHT : height;
    d->pages      = d->height / 8;
    d->address    = 0;
    d->present    = false;
    d->next_page  = 0;
    d->pages_left = 0;
    d->failures   = 0;
    memset(d->buffer, 0, sizeof(d->buffer));
}

static bool command(ssd1306_t *d, const uint8_t *cmds, uint8_t count)
{
    uint8_t packet[1 + 16];
    if (count > 16)
        return false;
    packet[0] = CTRL_COMMANDS;
    memcpy(packet + 1, cmds, count);
    int n = i2c_write_timeout_us(d->i2c, d->address, packet, 1 + count, false, I2C_TIMEOUT_US);
    if (n != 1 + count) {
        d->failures++;
        return false;
    }
    return true;
}

bool ssd1306_init(ssd1306_t *d, uint8_t address, uint8_t alt_address, bool rotate180)
{
    // Find the display by WRITING a no-op command (0xE3). Some SSD1306 boards
    // do not answer I2C reads, so a read-based check can miss a display that
    // is wired correctly; every SSD1306 accepts this write.
    const uint8_t nop[2] = { CTRL_COMMANDS, 0xE3 };
    const uint8_t candidates[2] = { address, alt_address };
    d->present = false;
    for (uint8_t i = 0; i < 2 && !d->present; i++) {
        if (candidates[i] == 0)
            continue;
        if (i2c_write_timeout_us(d->i2c, candidates[i], nop, 2, false, 2000) == 2) {
            d->address = candidates[i];
            d->present = true;
        }
    }
    if (!d->present)
        return false;

    // Standard SSD1306 start-up sequence (datasheet / Adafruit application note).
    const bool tall = (d->height > 32);
    const uint8_t seq1[] = {
        0xAE,                            // display off while configuring
        0xD5, 0x80,                      // clock divide / oscillator
        0xA8, (uint8_t)(d->height - 1),  // multiplex ratio = number of rows
        0xD3, 0x00,                      // display offset 0
        0x40,                            // start line 0
        0x8D, 0x14,                      // charge pump ON (runs from 3.3 V)
        0x20, 0x00,                      // horizontal addressing mode
    };
    const uint8_t seq2[] = {
        (uint8_t)(rotate180 ? 0xA0 : 0xA1),   // column order (mirror left/right)
        (uint8_t)(rotate180 ? 0xC0 : 0xC8),   // row order (mirror top/bottom)
        0xDA, (uint8_t)(tall ? 0x12 : 0x02),  // COM pin layout for this panel height
        0x81, (uint8_t)(tall ? 0xCF : 0x8F),  // contrast
        0xD9, 0xF1,                      // pre-charge period
        0xDB, 0x40,                      // VCOMH level
        0xA4,                            // show RAM contents
        0xA6,                            // normal (not inverted)
        0x2E,                            // no scrolling
        0xAF,                            // display ON
    };
    if (!command(d, seq1, sizeof(seq1)) || !command(d, seq2, sizeof(seq2))) {
        d->present = false;
        return false;
    }

    ssd1306_clear(d);
    ssd1306_flush_blocking(d);
    return true;
}

// ---- Drawing --------------------------------------------------------------

void ssd1306_clear(ssd1306_t *d)
{
    memset(d->buffer, 0, sizeof(d->buffer));
}

void ssd1306_set_pixel(ssd1306_t *d, int x, int y, bool on)
{
    if (x < 0 || y < 0 || x >= d->width || y >= d->height)
        return;
    // Byte = column x in page y/8; bit = row within that page (bit 0 = top).
    uint8_t *b    = &d->buffer[(y / 8) * d->width + x];
    uint8_t  mask = (uint8_t)(1u << (y & 7));
    *b = on ? (uint8_t)(*b | mask) : (uint8_t)(*b & ~mask);
}

void ssd1306_fill_rect(ssd1306_t *d, int x, int y, int w, int h, bool on)
{
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            ssd1306_set_pixel(d, xx, yy, on);
}

void ssd1306_draw_hline(ssd1306_t *d, int x, int y, int w)
{
    for (int xx = x; xx < x + w; xx++)
        ssd1306_set_pixel(d, xx, y, true);
}

void ssd1306_draw_rect(ssd1306_t *d, int x, int y, int w, int h)
{
    ssd1306_draw_hline(d, x, y, w);
    ssd1306_draw_hline(d, x, y + h - 1, w);
    for (int yy = y; yy < y + h; yy++) {
        ssd1306_set_pixel(d, x, yy, true);
        ssd1306_set_pixel(d, x + w - 1, yy, true);
    }
}

void ssd1306_draw_char(ssd1306_t *d, int x, int y, char c, uint8_t scale)
{
    if (scale == 0)
        scale = 1;
    if ((uint8_t)c < FONT_FIRST_CHAR || (uint8_t)c > FONT_LAST_CHAR)
        c = '?';
    const uint8_t *glyph = FONT5X7[(uint8_t)c - FONT_FIRST_CHAR];
    for (uint8_t col = 0; col < FONT_WIDTH; col++) {
        for (uint8_t row = 0; row < FONT_HEIGHT; row++) {
            if (glyph[col] & (1u << row))
                ssd1306_fill_rect(d, x + col * scale, y + row * scale, scale, scale, true);
        }
    }
}

void ssd1306_draw_text(ssd1306_t *d, int x, int y, const char *text, uint8_t scale)
{
    if (scale == 0)
        scale = 1;
    for (; *text; text++, x += 6 * scale)
        ssd1306_draw_char(d, x, y, *text, scale);
}

int ssd1306_text_width(const char *text, uint8_t scale)
{
    int n = (int)strlen(text);
    return n == 0 ? 0 : n * 6 * scale - scale;   // no gap after the last character
}

// ---- Sending ----------------------------------------------------------------

static bool send_page(ssd1306_t *d, uint8_t page)
{
    // Point the display's write cursor at this page, all columns ...
    const uint8_t window[] = { 0x21, 0, (uint8_t)(d->width - 1), 0x22, page, page };
    if (!command(d, window, sizeof(window)))
        return false;

    // ... then send the page's pixels in one transfer.
    uint8_t packet[1 + SSD1306_MAX_WIDTH];
    packet[0] = CTRL_DATA;
    memcpy(packet + 1, &d->buffer[page * d->width], d->width);
    int n = i2c_write_timeout_us(d->i2c, d->address, packet, 1 + d->width, false, I2C_TIMEOUT_US);
    if (n != 1 + d->width) {
        d->failures++;
        return false;
    }
    return true;
}

void ssd1306_start_flush(ssd1306_t *d)
{
    if (!d->present)
        return;
    d->next_page  = 0;
    d->pages_left = d->pages;
}

bool ssd1306_flushing(const ssd1306_t *d)
{
    return d->pages_left != 0;
}

void ssd1306_service_flush(ssd1306_t *d)
{
    if (d->pages_left == 0)
        return;
    if (!send_page(d, d->next_page)) {
        d->pages_left = 0;            // give up on this frame; the next one retries
        return;
    }
    d->next_page++;
    d->pages_left--;
}

void ssd1306_flush_blocking(ssd1306_t *d)
{
    ssd1306_start_flush(d);
    while (ssd1306_flushing(d))
        ssd1306_service_flush(d);
}

void ssd1306_set_power(ssd1306_t *d, bool on)
{
    if (!d->present)
        return;
    const uint8_t cmd = on ? 0xAF : 0xAE;
    command(d, &cmd, 1);
}
