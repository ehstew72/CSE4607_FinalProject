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
// Measured on the assembled glove (2026-12-08; 47k divider resistors, 69k on the ring), re-calibrated
// on the imu-experiment branch after repositioning the sensors (base anchored, tip free).
// Re-calibrated 2026-12-13 (index span 23 -> 46); templates rescaled to match.
static const flex_calibration_t FLEX_CALIBRATION[NUM_FINGERS] = {
    {  99, 140 },   // THUMB   (span 41)
    { 113, 159 },   // INDEX   (span 46)
    {  99, 155 },   // MIDDLE  (span 56)
    { 106, 149 },   // RING    (span 43)
    { 120, 165 },   // PINKY   (span 45)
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
    { 'L', {    0,   65,   209,  237,  232,    6,  96, 151 } },
    { 'V', {  118,    0,     0,  159,  152,    7, 104, 159 } },
    { 'W', {  121,    0,     0,  126,  226,    6,  96, 151 } },
    { 'H', {  155,    0,     0,  171,  180,  103,   7, 161 } },
    { 'O', {   93,  182,   154,  174,  124,    1, 124, 139 } },
    { 'T', {  120,  194,   136,  148,  238,    2, 148, 118 } },
    { 'A', {  110,  255,   255,  231,  229,    2, 120, 116 } },
    { 'B', {  236,  100,    31,   94,   22,    1, 117, 133 } },
    { 'C', {   63,  161,   159,  142,    0,    6, 123, 163 } },
    { 'E', {  211,  187,   203,  178,  176,    1, 128, 112 } },
    { 'F', {   75,  177,     0,   77,    0,    2, 119, 121 } },
    { 'G', {  111,  116,   214,  219,  255,  103,   4, 128 } },
    { 'D', {   68,  125,   177,  217,  181,    6, 117, 165 } },
    { 'I', {  111,  198,   200,  171,    0,    1, 139, 118 } },
    { 'K', {   25,   66,     4,  160,  170,    2, 108, 131 } },
    { 'P', {   81,    0,    87,  165,  222,  121, 136, 254 } },
    { 'Q', {   80,    0,   200,  220,  255,  138, 168, 246 } },
    { 'R', {  136,  110,   103,  154,  221,    0, 119, 124 } },
    { 'S', {  124,  255,   205,  195,  255,    2, 146, 123 } },
    { 'X', {  255,  200,   168,  213,  255,    6, 105, 159 } },
    { 'Y', {   12,  205,   143,  142,  113,    2, 112, 121 } },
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

// =============================================================================
// Flick keys (ASL keyboard mode): a quick wrist flick with the hand OPEN types
// one key. Directions are relative to the hand, named as if the palm faces down:
//   BACK  = fingertips flick toward the back of the hand (up)
//   PALM  = toward the palm side (down)
//   THUMB = toward the thumb side (left, right hand)
//   PINKY = toward the pinky side (right, right hand)
// Twisting the forearm does not count. Each burst prints a "# FLICK" line with
// its peak speeds - use those to tune the numbers below.
// =============================================================================
#define FLICK_KEYS_ENABLED      true
#define FLICK_KEY_BACK          '.'    // period
#define FLICK_KEY_PALM          '\n'   // Enter
#define FLICK_KEY_THUMB         '\b'   // Backspace
#define FLICK_KEY_PINKY         ' '    // space

#define FLICK_MIN_DPS           300.0f   // fingertip swing faster than this starts a flick (deg/s)
#define FLICK_END_DPS           120.0f   // ...and it ends when the swing slows under this
#define FLICK_DOMINANCE_PERCENT 150      // main direction must be 1.5x the other, else ignored
#define FLICK_MAX_TICKS         30       // flick must be over within 0.3 s (else it's arm movement)
#define FLICK_COOLDOWN_TICKS    40       // ignore 0.4 s after a flick (the swing back)

// "Open hand": every finger's filtered bend (0 = straight, 255 = bent) must be
// at or under its limit when the flick starts. Loose on purpose so a finger
// that isn't perfectly straight, or a buckling sensor, still counts as open.
// Ring and thumb are looser (ring sensor buckles; thumb rests a little bent).
// None of the current letters (L V W H O T) pass this check.
//                                                      THUMB INDEX MIDDLE RING PINKY
static const uint8_t FLICK_OPEN_MAX[NUM_FINGERS] = {   140,  110,   110,  150,  110 };

// =============================================================================
// Air mouse (mouse mode): point the hand like a laser pointer - turning it
// left/right/up/down moves the cursor. Only the turning SPEED is used (gyro),
// so there is no fixed "center": use the clutch to re-center your arm.
// Rolling the wrist does not move the cursor (room frame, see imu.h).
// =============================================================================
#define MOUSE_COUNTS_PER_DEG    12.0f   // cursor counts per degree turned (speed at startup)
// Serial keys + / - change the speed live (x MOUSE_GAIN_STEP each press,
// kept between MIN and MAX). Put the value you like back in MOUSE_COUNTS_PER_DEG.
#define MOUSE_GAIN_STEP         1.25f
#define MOUSE_GAIN_MIN          2.0f
#define MOUSE_GAIN_MAX          60.0f
#define MOUSE_DEADZONE_DPS      4.0f    // turning slower than this = no movement (hides hand tremor)
#define MOUSE_ACCEL_DPS         120.0f  // faster turns move further: x2 at this speed (0 = off)
#define MOUSE_INVERT_Y          false   // true = tilting up moves the cursor down

// Buttons: bending a finger presses, straightening releases (hold = drag).
// Two thresholds (hysteresis) so a finger near the edge doesn't chatter.
#define MOUSE_LEFT_FINGER       INDEX
#define MOUSE_RIGHT_FINGER      MIDDLE
#define MOUSE_PRESS_BEND        150     // filtered bend (0..255) at which a button goes down
#define MOUSE_RELEASE_BEND      90      // ...and back up
// Clutch: while this finger is bent, the cursor stays put (re-center your arm).
#define MOUSE_CLUTCH_FINGER     PINKY
#define MOUSE_CLUTCH_BEND       150
// Scroll: while this finger is bent, the cursor stays put and tilting the hand
// up/down scrolls (wheel steps; 1 step = about 3 lines on most computers).
#define MOUSE_SCROLL_FINGER     THUMB
#define MOUSE_SCROLL_PRESS_BEND   150   // filtered bend at which scrolling starts
#define MOUSE_SCROLL_RELEASE_BEND 90    // ...and stops
#define MOUSE_SCROLL_STEPS_PER_DEG 0.15f // wheel steps per degree tilted (scroll speed)
#define MOUSE_SCROLL_DEADZONE_DPS  8.0f // tilting slower than this = no scrolling
#define MOUSE_SCROLL_INVERT     false   // true = tilting up scrolls down
// Bending a finger nudges the hand, which would move the cursor off what you
// click. So movement is sent MOUSE_DELAY_TICKS late, and a press or release
// throws away the movement still waiting (the nudge) and freezes the cursor
// for MOUSE_CLICK_FREEZE_TICKS. 10 ms ticks.
#define MOUSE_DELAY_TICKS        8      // 80 ms
#define MOUSE_CLICK_FREEZE_TICKS 15     // 150 ms

// Longest typed text kept for the serial "keyboard" line.
#define TYPED_TEXT_MAX         64

#endif
