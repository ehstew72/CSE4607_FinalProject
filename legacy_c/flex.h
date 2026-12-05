// flex.h - Convert ADS7830 readings from a flex sensor voltage divider
#ifndef FLEX_H
#define FLEX_H

#include <stdbool.h>

typedef struct {
    float vref;        // ADC full-scale voltage (ADS7830 VIN, e.g. 3.3)
    float r_fixed;     // Fixed divider resistor in ohms
    bool  flex_on_top; // true:  VIN -- FLEX --+-- R_FIXED -- GND
                       // false: VIN -- R_FIXED --+-- FLEX -- GND
} flex_cfg_t;

// Raw 0-255 -> volts
float flex_volts(const flex_cfg_t *cfg, int raw);

// Raw 0-255 -> flex sensor resistance in ohms (negative if pinned at 0/255)
float flex_ohms(const flex_cfg_t *cfg, int raw);

#endif
