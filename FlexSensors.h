// FlexSensors.h - Reads, calibrates, normalises and filters the five glove flex sensors
#pragma once

#include <stdint.h>
#include "ADS7830.h"

// Finger identifiers. Use these instead of raw numbers, e.g. getFiltered(INDEX).
enum Finger : uint8_t {
    THUMB = 0,
    INDEX,
    MIDDLE,
    RING,
    PINKY,
    NUM_FINGERS
};

// Calibration for one finger: average raw ADC readings at the two extremes.
struct FlexCalibration {
    uint8_t straight;   // finger fully extended
    uint8_t bent;       // finger fully bent
};

class FlexSensors {
public:
    // Smallest allowed |bent - straight| in ADC counts. A smaller span means the
    // calibration is bad (sensor not connected, or the finger was not moved).
    static constexpr uint8_t MIN_CALIBRATION_SPAN = 10;

    // adc:      the ADS7830 the sensors are wired to
    // channels: ADC channel (0-7) for each finger, in Finger order
    FlexSensors(ADS7830 &adc, const uint8_t channels[NUM_FINGERS]);

    // Checks the channel map and ADC, then seeds the filters with a first reading.
    bool init();

    // Reads all five sensors and updates the raw, normalised and filtered values.
    // On an ADC failure it returns false and keeps the previous values.
    bool update();

    // Latest values (0-255). An invalid finger returns 0.
    uint8_t getRaw(uint8_t finger) const;
    uint8_t getNormalized(uint8_t finger) const;   // 0 = extended, 255 = fully bent
    uint8_t getFiltered(uint8_t finger) const;     // low-pass filtered normalised value
    void    getFilteredAll(uint8_t values[NUM_FINGERS]) const;

    // Sets one finger's calibration. Returns false (and keeps the old values)
    // if the finger is invalid or the span is smaller than MIN_CALIBRATION_SPAN.
    bool setCalibration(uint8_t finger, uint8_t straight, uint8_t bent);
    FlexCalibration getCalibration(uint8_t finger) const;
    bool isCalibrated(uint8_t finger) const;

    // Calibration capture: averages `samples` readings of all five fingers.
    // Hold every finger fully extended (or fully bent) while it runs.
    // Blocks for about samples x 10 ms. Returns false on an ADC failure,
    // in which case the stored calibration is not changed.
    bool captureStraight(uint16_t samples = 50);
    bool captureBent(uint16_t samples = 50);

    // Averages `samples` NORMALISED readings of all five fingers (uses the
    // current calibration). Used to record gesture templates. Blocks like the
    // capture functions above. Returns false on an ADC failure.
    bool captureNormalized(uint8_t averages[NUM_FINGERS], uint16_t samples = 50);

    // Takes a fresh reading and restarts every filter at it. Call after a
    // pause or a calibration change so the filtered output does not slowly
    // glide over from old values. Returns false on an ADC failure.
    bool reseedFilters();

    // Prints the calibration over USB serial, formatted so it can be pasted
    // into main.cpp as hard-coded values.
    void printCalibration() const;

    // Filter strength k: each update moves the output 1/2^k of the way to the
    // new value. 0 = no filtering, larger = smoother but slower. Range 0-6.
    void setFilterStrength(uint8_t k);

private:
    bool readAllRaw(uint8_t values[NUM_FINGERS]);
    bool averageAll(uint8_t averages[NUM_FINGERS], uint16_t samples, bool normalized);
    uint8_t normalize(uint8_t finger, uint8_t raw) const;

    ADS7830 &adc_;
    uint8_t  channel_[NUM_FINGERS];
    FlexCalibration calibration_[NUM_FINGERS];

    uint8_t  raw_[NUM_FINGERS];
    uint8_t  normalized_[NUM_FINGERS];
    uint16_t filterState_[NUM_FINGERS];   // filtered value x 256 (8 fractional bits)
    uint8_t  filterShift_;
};
