// flex_sensors.h - Reads, calibrates, normalises and filters the five glove flex sensors
#ifndef FLEX_SENSORS_H
#define FLEX_SENSORS_H

#include <stdbool.h>
#include <stdint.h>
#include "ads7830.h"

// Finger identifiers. Use these instead of raw numbers, e.g. flex_get_filtered(&flex, INDEX).
typedef enum {
    THUMB = 0,
    INDEX,
    MIDDLE,
    RING,
    PINKY,
    NUM_FINGERS
} finger_t;

// Calibration for one finger: average raw ADC readings at the two extremes.
typedef struct {
    uint8_t straight;   // finger fully extended
    uint8_t bent;       // finger fully bent
} flex_calibration_t;

// Smallest allowed |bent - straight| in ADC counts. A smaller span means the
// calibration is bad (sensor not connected, or the finger was not moved).
#define FLEX_MIN_CALIBRATION_SPAN 10

typedef struct {
    ads7830_t          *adc;
    uint8_t             channel[NUM_FINGERS];       // ADC input for each finger
    flex_calibration_t  calibration[NUM_FINGERS];
    uint8_t             raw[NUM_FINGERS];
    uint8_t             normalized[NUM_FINGERS];
    uint16_t            filter_state[NUM_FINGERS];  // filtered value x 256 (8 fractional bits)
    uint8_t             filter_shift;
} flex_sensors_t;

// adc:      the ADS7830 the sensors are wired to
// channels: ADC channel (0-7) for each finger, in finger_t order
// Starts "uncalibrated" ({0, 255}: normalised = raw). No I2C traffic.
void flex_setup(flex_sensors_t *flex, ads7830_t *adc, const uint8_t channels[NUM_FINGERS]);

// Checks the channel map and ADC, then seeds the filters with a first reading.
bool flex_init(flex_sensors_t *flex);

// Reads all five sensors and updates the raw, normalised and filtered values.
// On an ADC failure it returns false and keeps the previous values.
bool flex_update(flex_sensors_t *flex);

// Latest values (0-255). An invalid finger returns 0.
uint8_t flex_get_raw(const flex_sensors_t *flex, uint8_t finger);
uint8_t flex_get_normalized(const flex_sensors_t *flex, uint8_t finger);  // 0 = extended, 255 = fully bent
uint8_t flex_get_filtered(const flex_sensors_t *flex, uint8_t finger);    // low-pass filtered normalised value
void    flex_get_filtered_all(const flex_sensors_t *flex, uint8_t values[NUM_FINGERS]);

// Sets one finger's calibration. Returns false (and keeps the old values)
// if the finger is invalid or the span is smaller than FLEX_MIN_CALIBRATION_SPAN.
bool               flex_set_calibration(flex_sensors_t *flex, uint8_t finger, uint8_t straight, uint8_t bent);
flex_calibration_t flex_get_calibration(const flex_sensors_t *flex, uint8_t finger);
bool               flex_is_calibrated(const flex_sensors_t *flex, uint8_t finger);

// True if straight/bent are far enough apart to be a usable calibration.
bool flex_is_valid_span(uint8_t straight, uint8_t bent);

// "THUMB", "INDEX", ... for printing ("?" for an invalid finger).
const char *flex_finger_name(uint8_t finger);

// Takes a fresh reading and restarts every filter at it. Call after a
// pause or a calibration change so the filtered output does not slowly
// glide over from old values. Returns false on an ADC failure.
bool flex_reseed_filters(flex_sensors_t *flex);

// Prints the calibration over USB serial, formatted so it can be pasted
// into config.h as hard-coded values.
void flex_print_calibration(const flex_sensors_t *flex);

// Filter strength k: each update moves the output 1/2^k of the way to the
// new value. 0 = no filtering, larger = smoother but slower. Range 0-6.
void flex_set_filter_strength(flex_sensors_t *flex, uint8_t k);

#endif
