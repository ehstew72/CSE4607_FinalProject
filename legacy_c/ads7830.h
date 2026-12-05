// ads7830.h - Minimal driver for the ADS7830 8-channel, 8-bit I2C ADC
#ifndef ADS7830_H
#define ADS7830_H

#include <stdbool.h>
#include <stdint.h>
#include "hardware/i2c.h"

#define ADS7830_DEFAULT_ADDR  0x48   // AD0 = AD1 = GND
#define ADS7830_NUM_CHANNELS  8

typedef struct {
    i2c_inst_t *i2c;     // i2c0 or i2c1
    uint8_t     addr;    // 0x48 - 0x4B
    uint        sda;     // GPIO numbers (needed for bus recovery)
    uint        scl;
    uint        baud;
} ads7830_t;

// Set up the I2C pins/peripheral. Returns true if the chip answers.
bool ads7830_init(ads7830_t *dev, i2c_inst_t *i2c, uint sda, uint scl,
                  uint baud, uint8_t addr);

// True if the chip ACKs its address.
bool ads7830_present(ads7830_t *dev);

// Read one single-ended channel (0-7).
// Returns 0-255 on success, or a negative PICO_ERROR_* code on failure.
int ads7830_read(ads7830_t *dev, uint8_t channel);

// Read `count` consecutive channels starting at `first` into out[0..count-1].
// Returns the number of channels read successfully (== count if all OK).
// Failed channels are set to -1.
int ads7830_read_range(ads7830_t *dev, uint8_t first, uint8_t count, int *out);

#endif
