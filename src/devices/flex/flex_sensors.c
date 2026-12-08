// flex_sensors.c - Reads, calibrates, normalises and filters the five glove flex sensors
#include "flex_sensors.h"

#include <stdio.h>

static const char *const FINGER_NAMES[NUM_FINGERS] = { "THUMB", "INDEX", "MIDDLE", "RING", "PINKY" };

#define DEFAULT_FILTER_SHIFT 2   // alpha = 1/4 -> ~40 ms time constant at 100 Hz
#define MAX_FILTER_SHIFT     6

bool flex_is_valid_span(uint8_t straight, uint8_t bent)
{
    int32_t span = (int32_t)bent - (int32_t)straight;
    return span <= -FLEX_MIN_CALIBRATION_SPAN || span >= FLEX_MIN_CALIBRATION_SPAN;
}

const char *flex_finger_name(uint8_t finger)
{
    return (finger < NUM_FINGERS) ? FINGER_NAMES[finger] : "?";
}

void flex_setup(flex_sensors_t *flex, ads7830_t *adc, const uint8_t channels[NUM_FINGERS])
{
    flex->adc          = adc;
    flex->filter_shift = DEFAULT_FILTER_SHIFT;
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        flex->channel[f] = channels[f];
        // Default "uncalibrated" range: the full ADC range, so normalised = raw.
        // Replace with measured values via flex_set_calibration().
        flex->calibration[f].straight = 0;
        flex->calibration[f].bent     = 255;
        flex->raw[f]          = 0;
        flex->normalized[f]   = 0;
        flex->filter_state[f] = 0;
    }
}

bool flex_init(flex_sensors_t *flex)
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        if (flex->channel[f] >= ADS7830_NUM_CHANNELS)
            return false;
    }

    // Start each filter at the first reading instead of 0, so the output does
    // not slowly ramp up from 0 after power-on.
    return flex_reseed_filters(flex);
}

static bool read_all_raw(flex_sensors_t *flex, uint8_t values[NUM_FINGERS])
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        if (!ads7830_read_channel(flex->adc, flex->channel[f], &values[f]))
            return false;
    }
    return true;
}

static uint8_t normalize(const flex_sensors_t *flex, uint8_t finger, uint8_t raw)
{
    // normalized = 255 * (raw - straight) / (bent - straight)
    //
    // int32_t intermediates: (raw - straight) is -255..255 and 255 * that is
    // about +/-65,000, which would overflow 8- or 16-bit maths.
    // If the sensor's reading goes DOWN when bent, bent < straight, so both the
    // numerator and the denominator are negative and the result is still
    // positive. That handles both wiring directions with one formula.
    const flex_calibration_t *cal = &flex->calibration[finger];

    // Guard against divide-by-zero / unusable calibration.
    if (!flex_is_valid_span(cal->straight, cal->bent))
        return 0;

    int32_t span  = (int32_t)cal->bent - (int32_t)cal->straight;
    int32_t value = 255 * ((int32_t)raw - (int32_t)cal->straight) / span;

    // Readings past the calibration points (bent further than during
    // calibration, or hyper-extended) are clamped to the 0-255 range.
    if (value < 0)   value = 0;
    if (value > 255) value = 255;
    return (uint8_t)value;
}

bool flex_update(flex_sensors_t *flex)
{
    // Read every finger first; only commit the results if all reads succeeded.
    uint8_t new_raw[NUM_FINGERS];
    if (!read_all_raw(flex, new_raw))
        return false;

    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        flex->raw[f]        = new_raw[f];
        flex->normalized[f] = normalize(flex, f, new_raw[f]);

        // ---- First-order IIR low-pass filter (fixed point) ----
        //   y[n] = y[n-1] + alpha * (x[n] - y[n-1]),   alpha = 1 / 2^k
        //
        // The state is stored x256 (8 fractional bits). Without those extra
        // bits, an error smaller than 2^k counts would divide down to 0 and the
        // output would never quite reach the input.
        int32_t target = (int32_t)flex->normalized[f] << 8;          // 0 .. 65280
        int32_t error  = target - (int32_t)flex->filter_state[f];    // -65280 .. 65280
        flex->filter_state[f] = (uint16_t)((int32_t)flex->filter_state[f] + error / (1 << flex->filter_shift));
    }
    return true;
}

bool flex_reseed_filters(flex_sensors_t *flex)
{
    if (!flex_update(flex))
        return false;
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        flex->filter_state[f] = (uint16_t)(flex->normalized[f] << 8);
    return true;
}

uint8_t flex_get_raw(const flex_sensors_t *flex, uint8_t finger)
{
    return (finger < NUM_FINGERS) ? flex->raw[finger] : 0;
}

uint8_t flex_get_normalized(const flex_sensors_t *flex, uint8_t finger)
{
    return (finger < NUM_FINGERS) ? flex->normalized[finger] : 0;
}

uint8_t flex_get_filtered(const flex_sensors_t *flex, uint8_t finger)
{
    if (finger >= NUM_FINGERS)
        return 0;
    // Round the fixed-point state back to a whole number: add 0.5 (=128/256), drop the fraction.
    uint32_t rounded = ((uint32_t)flex->filter_state[finger] + 128) >> 8;
    return (uint8_t)(rounded > 255 ? 255 : rounded);
}

void flex_get_filtered_all(const flex_sensors_t *flex, uint8_t values[NUM_FINGERS])
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        values[f] = flex_get_filtered(flex, f);
}

bool flex_set_calibration(flex_sensors_t *flex, uint8_t finger, uint8_t straight, uint8_t bent)
{
    if (finger >= NUM_FINGERS)
        return false;
    if (!flex_is_valid_span(straight, bent))
        return false;

    flex->calibration[finger].straight = straight;
    flex->calibration[finger].bent     = bent;
    return true;
}

flex_calibration_t flex_get_calibration(const flex_sensors_t *flex, uint8_t finger)
{
    flex_calibration_t none = { 0, 0 };
    return (finger < NUM_FINGERS) ? flex->calibration[finger] : none;
}

bool flex_is_calibrated(const flex_sensors_t *flex, uint8_t finger)
{
    if (finger >= NUM_FINGERS)
        return false;
    return flex_is_valid_span(flex->calibration[finger].straight, flex->calibration[finger].bent);
}

void flex_print_calibration(const flex_sensors_t *flex)
{
    printf("# Flex calibration (straight, bent):\n");
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        printf("#   %-6s A%u  straight=%3u  bent=%3u  %s\n",
               FINGER_NAMES[f], flex->channel[f],
               flex->calibration[f].straight, flex->calibration[f].bent,
               flex_is_calibrated(flex, f) ? "" : "<-- INVALID: span too small, finger reads 0");
    }
    printf("# Paste into config.h to hard-code:\n");
    printf("#   static const flex_calibration_t FLEX_CALIBRATION[NUM_FINGERS] = {\n");
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        printf("#       { %3u, %3u },   // %s\n",
               flex->calibration[f].straight, flex->calibration[f].bent, FINGER_NAMES[f]);
    printf("#   };\n");
}

void flex_set_filter_strength(flex_sensors_t *flex, uint8_t k)
{
    flex->filter_shift = (k > MAX_FILTER_SHIFT) ? MAX_FILTER_SHIFT : k;
}
