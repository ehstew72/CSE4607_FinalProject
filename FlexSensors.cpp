// FlexSensors.cpp - Reads, calibrates, normalises and filters the five glove flex sensors
#include "FlexSensors.h"

#include <stdio.h>
#include "pico/stdlib.h"

static const char *const FINGER_NAMES[NUM_FINGERS] = { "THUMB", "INDEX", "MIDDLE", "RING", "PINKY" };

static constexpr uint8_t  DEFAULT_FILTER_SHIFT  = 2;   // alpha = 1/4 -> ~40 ms time constant at 100 Hz
static constexpr uint8_t  MAX_FILTER_SHIFT      = 6;
static constexpr uint32_t CALIBRATION_SAMPLE_MS = 10;  // spacing between calibration samples

FlexSensors::FlexSensors(ADS7830 &adc, const uint8_t channels[NUM_FINGERS])
    : adc_(adc), filterShift_(DEFAULT_FILTER_SHIFT)
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        channel_[f]     = channels[f];
        // Default "uncalibrated" range: the full ADC range, so normalised = raw.
        // Replace with measured values via setCalibration() or captureStraight()/captureBent().
        calibration_[f] = { 0, 255 };
        raw_[f]         = 0;
        normalized_[f]  = 0;
        filterState_[f] = 0;
    }
}

bool FlexSensors::init()
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        if (channel_[f] >= ADS7830::NUM_CHANNELS)
            return false;
    }

    // Start each filter at the first reading instead of 0, so the output does
    // not slowly ramp up from 0 after power-on.
    return reseedFilters();
}

bool FlexSensors::reseedFilters()
{
    if (!update())
        return false;
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        filterState_[f] = (uint16_t)(normalized_[f] << 8);
    return true;
}

bool FlexSensors::readAllRaw(uint8_t values[NUM_FINGERS])
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        if (!adc_.readChannel(channel_[f], values[f]))
            return false;
    }
    return true;
}

bool FlexSensors::update()
{
    // Read every finger first; only commit the results if all reads succeeded.
    uint8_t newRaw[NUM_FINGERS];
    if (!readAllRaw(newRaw))
        return false;

    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        raw_[f]        = newRaw[f];
        normalized_[f] = normalize(f, newRaw[f]);

        // ---- First-order IIR low-pass filter (fixed point) ----
        //   y[n] = y[n-1] + alpha * (x[n] - y[n-1]),   alpha = 1 / 2^k
        //
        // The state is stored x256 (8 fractional bits). Without those extra
        // bits, an error smaller than 2^k counts would divide down to 0 and the
        // output would never quite reach the input.
        int32_t target = (int32_t)normalized_[f] << 8;          // 0 .. 65280
        int32_t error  = target - (int32_t)filterState_[f];     // -65280 .. 65280
        filterState_[f] = (uint16_t)((int32_t)filterState_[f] + error / (1 << filterShift_));
    }
    return true;
}

uint8_t FlexSensors::normalize(uint8_t finger, uint8_t raw) const
{
    // normalized = 255 * (raw - straight) / (bent - straight)
    //
    // int32_t intermediates: (raw - straight) is -255..255 and 255 * that is
    // about +/-65,000, which would overflow 8- or 16-bit maths.
    // If the sensor's reading goes DOWN when bent, bent < straight, so both the
    // numerator and the denominator are negative and the result is still
    // positive. That handles both wiring directions with one formula.
    int32_t span = (int32_t)calibration_[finger].bent - (int32_t)calibration_[finger].straight;

    // Guard against divide-by-zero / unusable calibration.
    if (span > -MIN_CALIBRATION_SPAN && span < MIN_CALIBRATION_SPAN)
        return 0;

    int32_t value = 255 * ((int32_t)raw - (int32_t)calibration_[finger].straight) / span;

    // Readings past the calibration points (bent further than during
    // calibration, or hyper-extended) are clamped to the 0-255 range.
    if (value < 0)   value = 0;
    if (value > 255) value = 255;
    return (uint8_t)value;
}

uint8_t FlexSensors::getRaw(uint8_t finger) const
{
    return (finger < NUM_FINGERS) ? raw_[finger] : 0;
}

uint8_t FlexSensors::getNormalized(uint8_t finger) const
{
    return (finger < NUM_FINGERS) ? normalized_[finger] : 0;
}

uint8_t FlexSensors::getFiltered(uint8_t finger) const
{
    if (finger >= NUM_FINGERS)
        return 0;
    // Round the fixed-point state back to a whole number: add 0.5 (=128/256), drop the fraction.
    uint32_t rounded = ((uint32_t)filterState_[finger] + 128) >> 8;
    return (uint8_t)(rounded > 255 ? 255 : rounded);
}

void FlexSensors::getFilteredAll(uint8_t values[NUM_FINGERS]) const
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        values[f] = getFiltered(f);
}

bool FlexSensors::setCalibration(uint8_t finger, uint8_t straight, uint8_t bent)
{
    if (finger >= NUM_FINGERS)
        return false;

    int32_t span = (int32_t)bent - (int32_t)straight;
    if (span > -MIN_CALIBRATION_SPAN && span < MIN_CALIBRATION_SPAN)
        return false;

    calibration_[finger] = { straight, bent };
    return true;
}

FlexCalibration FlexSensors::getCalibration(uint8_t finger) const
{
    if (finger >= NUM_FINGERS)
        return { 0, 0 };
    return calibration_[finger];
}

bool FlexSensors::isCalibrated(uint8_t finger) const
{
    if (finger >= NUM_FINGERS)
        return false;
    int32_t span = (int32_t)calibration_[finger].bent - (int32_t)calibration_[finger].straight;
    return span <= -MIN_CALIBRATION_SPAN || span >= MIN_CALIBRATION_SPAN;
}

// Averages raw readings, or normalised readings if `normalized` is true.
bool FlexSensors::averageAll(uint8_t averages[NUM_FINGERS], uint16_t samples, bool normalized)
{
    if (samples == 0)
        return false;

    // uint32_t sums: 255 x 65535 samples still fits easily.
    uint32_t sum[NUM_FINGERS] = { 0 };
    uint8_t  reading[NUM_FINGERS];

    for (uint16_t s = 0; s < samples; s++) {
        if (!readAllRaw(reading))
            return false;
        for (uint8_t f = 0; f < NUM_FINGERS; f++)
            sum[f] += normalized ? normalize(f, reading[f]) : reading[f];
        sleep_ms(CALIBRATION_SAMPLE_MS);   // spread samples out so they average real noise
    }

    // Rounded average: add half the divisor before dividing.
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        averages[f] = (uint8_t)((sum[f] + samples / 2) / samples);
    return true;
}

bool FlexSensors::captureStraight(uint16_t samples)
{
    uint8_t average[NUM_FINGERS];
    if (!averageAll(average, samples, false))
        return false;
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        calibration_[f].straight = average[f];
    return true;
}

bool FlexSensors::captureBent(uint16_t samples)
{
    uint8_t average[NUM_FINGERS];
    if (!averageAll(average, samples, false))
        return false;
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        calibration_[f].bent = average[f];
    return true;
}

bool FlexSensors::captureNormalized(uint8_t averages[NUM_FINGERS], uint16_t samples)
{
    return averageAll(averages, samples, true);
}

void FlexSensors::printCalibration() const
{
    printf("# Flex calibration (straight, bent):\n");
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        printf("#   %-6s A%u  straight=%3u  bent=%3u  %s\n",
               FINGER_NAMES[f], channel_[f],
               calibration_[f].straight, calibration_[f].bent,
               isCalibrated(f) ? "" : "<-- INVALID: span too small, finger reads 0");
    }
    printf("# Paste into main.cpp to hard-code:\n");
    printf("#   const FlexCalibration FLEX_CALIBRATION[NUM_FINGERS] = {\n");
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        printf("#       { %3u, %3u },   // %s\n",
               calibration_[f].straight, calibration_[f].bent, FINGER_NAMES[f]);
    printf("#   };\n");
}

void FlexSensors::setFilterStrength(uint8_t k)
{
    filterShift_ = (k > MAX_FILTER_SHIFT) ? MAX_FILTER_SHIFT : k;
}
