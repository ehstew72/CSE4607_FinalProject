// ads7830.c - Driver for the TI ADS7830 8-channel, 8-bit I2C ADC
#include "ads7830.h"

#include <stddef.h>

// ---------------------------------------------------------------------------
// Command byte (ADS7830 datasheet, "Command Byte" table)
//
//   bit:   7  |  6   5   4  |  3    2  | 1  0
//         SD  | C2  C1  C0  | PD1  PD0 |  x  x
//
//   SD = 1  -> single-ended input (channel measured against COM, which is GND)
//
//   Single-ended channel select (C2 C1 C0), from the datasheet table:
//     000 = CH0   100 = CH1
//     001 = CH2   101 = CH3
//     010 = CH4   110 = CH5
//     011 = CH6   111 = CH7
//   i.e. C2 is the channel's lowest bit, and C1 C0 are the channel's upper two bits.
//
//   PD1 PD0 (power-down select):
//     00 = power down between conversions
//     01 = internal reference OFF, ADC ON   <- used here
//     10 = internal reference ON,  ADC OFF
//     11 = internal reference ON,  ADC ON
//
//   The Adafruit board ties the REF pin to VIN, so the external reference is
//   VIN (3.3 V) and the internal 2.5 V reference is not needed. Keeping the
//   ADC on avoids a wake-up delay before each conversion.
// ---------------------------------------------------------------------------
#define CMD_SINGLE_ENDED   0x80   // SD = 1
#define CMD_REF_OFF_ADC_ON 0x04   // PD1 PD0 = 01

// Maximum time for one I2C transfer. At 400 kHz a 1-byte transfer takes about
// 50 us, so this only matters when the bus is faulty. It keeps a wiring
// problem from freezing the program.
#define I2C_TIMEOUT_US 2000

void ads7830_setup(ads7830_t *adc, i2c_inst_t *i2c, uint8_t address)
{
    adc->i2c           = i2c;
    adc->address       = address;
    adc->failure_count = 0;
}

static uint8_t command_byte(uint8_t channel)
{
    // Move the channel's lowest bit to C2, and its upper two bits to C1 C0.
    //   CH1 = 001 -> 100,  CH2 = 010 -> 001,  CH5 = 101 -> 110, ...
    uint8_t select = (uint8_t)(((channel & 0x01) << 2) | (channel >> 1));
    return (uint8_t)(CMD_SINGLE_ENDED | (select << 4) | CMD_REF_OFF_ADC_ON);
}

bool ads7830_probe(ads7830_t *adc)
{
    uint8_t value;
    return ads7830_read_channel(adc, 0, &value);
}

bool ads7830_read_channel(ads7830_t *adc, uint8_t channel, uint8_t *value)
{
    if (channel >= ADS7830_NUM_CHANNELS)
        return false;

    uint8_t command = command_byte(channel);
    uint8_t result;

    // 1) Write the command byte. nostop = true keeps control of the bus
    //    (repeated START), so no other transaction can get in between.
    int written = i2c_write_timeout_us(adc->i2c, adc->address, &command, 1, true, I2C_TIMEOUT_US);
    if (written != 1) {
        adc->failure_count++;
        return false;
    }

    // 2) Read the 8-bit conversion result, then send STOP to release the bus.
    int read = i2c_read_timeout_us(adc->i2c, adc->address, &result, 1, false, I2C_TIMEOUT_US);
    if (read != 1) {
        adc->failure_count++;
        return false;
    }

    *value = result;
    return true;
}

bool ads7830_read_channels(ads7830_t *adc, uint8_t *values, uint8_t count)
{
    if (values == NULL || count == 0 || count > ADS7830_NUM_CHANNELS)
        return false;

    // Read into a local buffer first, so a failure part-way through never
    // leaves the caller with a mix of new and stale readings.
    uint8_t buffer[ADS7830_NUM_CHANNELS];
    for (uint8_t channel = 0; channel < count; channel++) {
        if (!ads7830_read_channel(adc, channel, &buffer[channel]))
            return false;
    }

    for (uint8_t i = 0; i < count; i++)
        values[i] = buffer[i];
    return true;
}
