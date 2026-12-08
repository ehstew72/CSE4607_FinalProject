// ads7830.h - Driver for the TI ADS7830 8-channel, 8-bit I2C ADC (Adafruit breakout)
//
// The driver only performs ADS7830 transactions. It does NOT configure the I2C
// pins or baud rate, so the bus can be shared with other devices such as the
// BNO085 IMU. Set up the I2C bus once in main() before using it.
#ifndef ADS7830_H
#define ADS7830_H

#include <stdbool.h>
#include <stdint.h>
#include "hardware/i2c.h"

#define ADS7830_DEFAULT_ADDRESS 0x48   // AD0 = AD1 = GND (0x48-0x4B possible)
#define ADS7830_NUM_CHANNELS    8      // single-ended inputs A0-A7

typedef struct {
    i2c_inst_t *i2c;
    uint8_t     address;
    uint32_t    failure_count;   // failed I2C transactions since power-up
} ads7830_t;

// Fills in the struct (no I2C traffic).
void ads7830_setup(ads7830_t *adc, i2c_inst_t *i2c, uint8_t address);

// Confirms the ADS7830 answers by performing one real conversion.
bool ads7830_probe(ads7830_t *adc);

// Reads one single-ended channel (0-7).
// Returns true and writes 0-255 to *value on success.
// Returns false (and leaves *value unchanged) for an invalid channel or I2C failure.
bool ads7830_read_channel(ads7830_t *adc, uint8_t channel, uint8_t *value);

// Reads channels 0 .. count-1 into values[0 .. count-1] (count = 1-8).
// Returns true only if every channel was read. On failure `values` is left unchanged.
bool ads7830_read_channels(ads7830_t *adc, uint8_t *values, uint8_t count);

#endif
