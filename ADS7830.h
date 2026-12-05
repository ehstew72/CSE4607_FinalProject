// ADS7830.h - Driver for the TI ADS7830 8-channel, 8-bit I2C ADC (Adafruit breakout)
//
// The driver only performs ADS7830 transactions. It does NOT configure the I2C
// pins or baud rate, so the bus can be shared with other devices such as the
// BNO085 IMU. Set up the I2C bus once in main() before calling init().
#pragma once

#include <stdint.h>
#include "hardware/i2c.h"

class ADS7830 {
public:
    static constexpr uint8_t DEFAULT_ADDRESS = 0x48;  // AD0 = AD1 = GND (0x48-0x4B possible)
    static constexpr uint8_t NUM_CHANNELS    = 8;     // single-ended inputs A0-A7

    ADS7830(i2c_inst_t *i2c, uint8_t address = DEFAULT_ADDRESS);

    // Confirms the ADS7830 answers by performing one real conversion.
    // The I2C bus must already be initialised.
    bool init();

    // Reads one single-ended channel (0-7).
    // Returns true and writes 0-255 to `value` on success.
    // Returns false (and leaves `value` unchanged) for an invalid channel or I2C failure.
    bool readChannel(uint8_t channel, uint8_t &value);

    // Reads channels 0 .. count-1 into values[0 .. count-1] (count = 1-8).
    // Returns true only if every channel was read. On failure `values` is left unchanged.
    bool readChannels(uint8_t *values, uint8_t count);

    // Number of failed I2C transactions since power-up (useful for diagnostics).
    uint32_t failureCount() const { return failureCount_; }

private:
    // Builds the ADS7830 command byte for a single-ended channel.
    static uint8_t commandByte(uint8_t channel);

    i2c_inst_t *i2c_;
    uint8_t     address_;
    uint32_t    failureCount_;
};
