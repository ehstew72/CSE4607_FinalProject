// config.h - Everything you are likely to tune, in one place:
//            wiring, timing, calibration, letter templates and thresholds.
#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>
#include <stdint.h>
#include "hardware/i2c.h"
#include "flex_sensors.h"
#include "gesture_classifier.h"

// =============================================================================
// Wiring (Pico 2 W)
// =============================================================================
// Shared I2C bus: ADS7830 (0x48) + BNO085 (0x4A)
#define I2C_PORT               i2c0
#define I2C_SDA_PIN            16   // physical pin 21
#define I2C_SCL_PIN            17   // physical pin 22
#define I2C_BAUD               400000

#define IMU_ADDRESS            0x4A
#define IMU_RST_PIN            5   // physical pin 7

// Buttons: momentary, between the GPIO and GND (internal pull-up).
#define CAL_BUTTON_PIN         15   // physical pin 20 (GND on pin 18)
#define MODE_BUTTON_PIN        14   // physical pin 19 (GND on pin 18)
#define BUTTON_DEBOUNCE_TICKS  3   // 3 x 10 ms = 30 ms

// Bluetooth mouse test (mouse mode serial keys i/j/k/l): counts per key press.
#define MOUSE_TEST_STEP        30

// OLED display (Adafruit SSD1306 128x64), optional: the glove runs without it.
// The board's label says 0x3D; 0x3C is tried too (the ADDR jumper's other setting).
#define DISPLAY_ADDRESS        0x3D
#define DISPLAY_ALT_ADDRESS    0x3C
#define DISPLAY_WIDTH          128
#define DISPLAY_HEIGHT         64   // screen layouts are designed for 64
#define DISPLAY_ROTATE_180     false   // flip if it reads upside down on the wrist
#define DISPLAY_FRAME_MS       100   // at most 10 redraws per second
#define DISPLAY_SLEEP_MS       60000   // panel off after 60 s idle (0 = never)
#define DISPLAY_BANNER_MS      1500   // "CAL DONE" etc. stay up this long

// ADC input used by each finger, in finger_t order (THUMB, INDEX, MIDDLE, RING, PINKY).
// Wiring (right hand): A0 = pinky, A1 = ring, A2 = middle, A3 = index, A4 = thumb.
//                                                       THUMB INDEX MIDDLE RING PINKY
static const uint8_t FINGER_CHANNELS[NUM_FINGERS] = {   4,    3,     2,    1,    0 };

// =============================================================================
// Timing
// =============================================================================
#define TICK_PERIOD_US         10000   // 100 Hz: sensors, buttons, state machine
#define PRINT_EVERY_TICKS      10   // 10 Hz reading stream

#define CAPTURE_TICKS          50   // samples averaged per pose (0.5 s)
#define COUNTDOWN_TICKS        300   // 3 s to get into each pose
#define RECORD_WAIT_TICKS      1000   // 10 s to type the letter after 'r'

// =============================================================================
// Flex calibration { straight, bent } per finger. {0, 255} = uncalibrated.
// Calibrate with the CAL button (or 'c'), then press 'p' and paste here.
// =============================================================================
// Measured on the assembled glove (2026-12-08, 22k divider resistors).
static const flex_calibration_t FLEX_CALIBRATION[NUM_FINGERS] = {
    { 144, 170 },   // THUMB   (span 26)
    { 150, 188 },   // INDEX   (span 38)
    { 143, 182 },   // MIDDLE  (span 39)
    { 159, 186 },   // RING    (span 27)
    { 133, 192 },   // PINKY   (span 59)
};

// =============================================================================
// Letter recognition
// =============================================================================
// Templates: fingers 0 = extended / 255 = bent; gravity 128 = 0 g (see
// gesture_classifier.h). Record your own in ASL mode: press 'r', then the
// letter, hold the pose, and paste the printed line here ('t' prints all).
//
// Recorded on the assembled glove with the IMU attached (2026-12-08).
// Gravity (GX GY GZ) is part of every template, so hold each letter at the
// angle it was recorded at. Closest pairs: L-T (differ in thumb + index) and
// V-W / V-H (H is V turned sideways - gravity tells them apart).
static const gesture_template_t GESTURE_TEMPLATES[] = {
    //       THUMB INDEX MIDDLE RING PINKY   GX   GY   GZ
    { 'L', {    0,   89,   239,  255,  242,   21, 152, 191 } },
    { 'V', {  180,   46,     0,  222,  182,   26, 146, 199 } },
    { 'W', {  160,    0,     0,   71,  229,   43, 150, 218 } },
    { 'H', {  218,   46,     0,  141,  168,   89,  15, 169 } },
    { 'O', {   39,  154,   137,  103,   96,    9, 131, 169 } },
    { 'T', {   91,  195,   208,  226,  246,   34, 169, 201 } },
};

// Weights in quarters: 4 = x1.0, 2 = x0.5, 0 = ignore.
#define GESTURE_FINGER_WEIGHT  4
#define GESTURE_GRAVITY_WEIGHT 8   // orientation ON, x2: each gravity axis counts like two fingers
                                   // (V and H have nearly the same fingers; gravity separates them)

// Weighted squared-distance threshold over 8 features (5 fingers + 3 gravity at x2,
// so 5 + 3*2 = 11 "finger-equivalents"). 44000 allows an average error of about
// 63 counts (25%) per feature: sqrt(44000 / 11) = 63. Lower = stricter.
// (Was weight 4 / 32000; raised because V vs H was unreliable on the glove.)
#define GESTURE_MAX_DISTANCE   44000
// The runner-up letter must be at least this % as far as the best match (200 = 2x).
#define GESTURE_MARGIN_PERCENT 200
// Same result for this many ticks in a row before it counts (30 x 10 ms = 0.3 s).
#define GESTURE_STABLE_TICKS   30
// Only confirm a new letter while the IMU says the hand is still.
#define GESTURE_REQUIRE_STILL  true

// Longest typed text kept for the serial "keyboard" line.
#define TYPED_TEXT_MAX         64

#endif
