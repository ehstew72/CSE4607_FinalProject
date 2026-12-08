// config.h - Everything you are likely to tune, in one place:
//            wiring, timing, calibration, letter templates and thresholds.
#pragma once

#include <stdint.h>
#include "hardware/i2c.h"
#include "FlexSensors.h"
#include "GestureClassifier.h"

// =============================================================================
// Wiring (Pico 2 W)
// =============================================================================
// Shared I2C bus: ADS7830 (0x48) + BNO085 (0x4A)
#define I2C_PORT i2c0
inline constexpr uint8_t  I2C_SDA_PIN  = 16;        // physical pin 21
inline constexpr uint8_t  I2C_SCL_PIN  = 17;        // physical pin 22
inline constexpr uint32_t I2C_BAUD     = 400000;

inline constexpr uint8_t  IMU_ADDRESS  = 0x4A;
inline constexpr uint8_t  IMU_RST_PIN  = 5;         // physical pin 7
inline constexpr int      IMU_INIT_ATTEMPTS = 3;    // then continue without the IMU

// Buttons: momentary, between the GPIO and GND (internal pull-up).
inline constexpr uint8_t  CAL_BUTTON_PIN  = 15;     // physical pin 20 (GND on pin 18)
inline constexpr uint8_t  MODE_BUTTON_PIN = 14;     // physical pin 19 (GND on pin 18)
inline constexpr uint8_t  BUTTON_DEBOUNCE_TICKS = 3; // 3 x 10 ms = 30 ms

// OLED display (Adafruit SSD1306 128x64), optional: the glove runs without it.
// The board's label says 0x3D; 0x3C is tried too (the ADDR jumper's other setting).
inline constexpr uint8_t  DISPLAY_ADDRESS     = 0x3D;
inline constexpr uint8_t  DISPLAY_ALT_ADDRESS = 0x3C;
inline constexpr uint8_t  DISPLAY_WIDTH       = 128;
inline constexpr uint8_t  DISPLAY_HEIGHT      = 64;   // screen layouts are designed for 64
inline constexpr bool     DISPLAY_ROTATE_180  = false; // flip if it reads upside down on the wrist
inline constexpr uint32_t DISPLAY_FRAME_MS    = 100;  // at most 10 redraws per second
inline constexpr uint32_t DISPLAY_SLEEP_MS    = 60000; // panel off after 60 s idle (0 = never)
inline constexpr uint32_t DISPLAY_BANNER_MS   = 1500; // "CAL DONE" etc. stay up this long

// ADC input used by each finger, in Finger order (THUMB, INDEX, MIDDLE, RING, PINKY).
// Wiring (right hand): A0 = pinky, A1 = ring, A2 = middle, A3 = index, A4 = thumb.
//                                                       THUMB INDEX MIDDLE RING PINKY
inline constexpr uint8_t FINGER_CHANNELS[NUM_FINGERS] = {   4,    3,     2,    1,    0 };

// =============================================================================
// Timing
// =============================================================================
inline constexpr uint32_t TICK_PERIOD_US  = 10000;   // 100 Hz: sensors, buttons, state machine
inline constexpr uint32_t PRINT_EVERY_TICKS = 10;    // 10 Hz reading stream

inline constexpr uint16_t CAPTURE_TICKS    = 50;     // samples averaged per pose (0.5 s)
inline constexpr uint16_t COUNTDOWN_TICKS  = 300;    // 3 s to get into each pose
inline constexpr uint16_t RECORD_WAIT_TICKS = 1000;  // 10 s to type the letter after 'r'

// =============================================================================
// Flex calibration { straight, bent } per finger. {0, 255} = uncalibrated.
// Calibrate with the CAL button (or 'c'), then press 'p' and paste here.
// =============================================================================
// Measured on the assembled glove (2026-12-08, 22k divider resistors).
inline constexpr FlexCalibration FLEX_CALIBRATION[NUM_FINGERS] = {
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
// GestureClassifier.h). Record your own in ASL mode: press 'r', then the
// letter, hold the pose, and paste the printed line here ('t' prints all).
//
// The gravity values below are placeholders (128) - they are ignored while
// GESTURE_GRAVITY_WEIGHT is 0. Once you have re-recorded every template with
// the IMU attached, set the weight to e.g. 4 (x1.0).
inline constexpr GestureTemplate GESTURE_TEMPLATES[] = {
    //       THUMB INDEX MIDDLE RING PINKY   GX   GY   GZ
    { 'L', {    0,    0,   255,  255,  255,  128, 128, 128 } },   // thumb + index out
    { 'V', {  200,    0,     0,  255,  255,  128, 128, 128 } },   // index + middle out
    { 'W', {  200,    0,     0,    0,  255,  128, 128, 128 } },   // index + middle + ring out
};

// Weights in quarters: 4 = x1.0, 2 = x0.5, 0 = ignore.
inline constexpr uint8_t GESTURE_FINGER_WEIGHT  = 4;
inline constexpr uint8_t GESTURE_GRAVITY_WEIGHT = 0;   // 0 until templates include gravity

// Weighted squared-distance threshold. With only the 5 fingers counted,
// 20000 allows an average error of about 63 counts (25%) per finger:
// sqrt(20000 / 5) = 63. When the gravity weight is turned on, scale this up
// (about x8/5 at equal weights) and re-tune from CSV data.
inline constexpr uint32_t GESTURE_MAX_DISTANCE   = 20000;
// The runner-up letter must be at least this % as far as the best match (200 = 2x).
inline constexpr uint16_t GESTURE_MARGIN_PERCENT = 200;
// Same result for this many ticks in a row before it counts (30 x 10 ms = 0.3 s).
inline constexpr uint16_t GESTURE_STABLE_TICKS   = 30;
// Only confirm a new letter while the IMU says the hand is still (ignored without IMU).
inline constexpr bool     GESTURE_REQUIRE_STILL  = true;

// Longest typed text kept for the serial "keyboard" line.
inline constexpr uint16_t TYPED_TEXT_MAX = 64;
