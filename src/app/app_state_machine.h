// app_state_machine.h - Top-level glove behaviour (see the state diagram below)
//
//            MODE btn / 'm'                 MODE btn / 'm'
//   ┌──────────────┐ ───────────► ┌──────────────┐
//   │ ASL_KEYBOARD │              │    MOUSE     │  (air mouse: point to move, bend fingers to click)
//   └──────────────┘ ◄─────────── └──────────────┘
//      │   ▲   │ 'r'                  │   ▲
//      │   │   ▼                      │   │
//      │   │ RECORDING (template)     │   │
//      │   │                          │   │
//      │   └── done/error/cancel ─────┼───┘  (returns to the mode it came from)
//      ▼                              ▼
//   ┌──────────────────────────────────────┐
//   │ CALIBRATING  (CAL btn / 'c')         │
//   │  countdown -> capture straight ->    │
//   │  countdown -> capture bent -> check  │
//   └──────────────────────────────────────┘
//
// Nothing here ever sleeps: app_tick() is called every 10 ms and each state
// does one small step, so the IMU, LED, OLED and serial keep running during
// calibration.
//
// Letters typed in ASL mode go to the computer over Bluetooth (ble_hid.h).
// In ASL mode a quick wrist flick with the hand open types space / period /
// Enter / backspace (flick_detector.h, settings in config.h).
//
// The IMU is required: if it stops sending (imu_alive() false), the app is
// PAUSED - no state runs, nothing is sent - until the glove is reset.
#ifndef APP_STATE_MACHINE_H
#define APP_STATE_MACHINE_H

#include <stdbool.h>
#include <stdint.h>
#include "pico/time.h"
#include "ads7830.h"
#include "flex_sensors.h"
#include "gesture_classifier.h"
#include "flick_detector.h"
#include "status_led.h"
#include "glove_display.h"
#include "imu.h"
#include "ble_hid.h"
#include "config.h"

typedef enum {
    STATE_ASL_KEYBOARD,
    STATE_MOUSE,
    STATE_CALIBRATING,
    STATE_RECORDING
} app_state_t;

typedef enum {
    EVENT_NONE,
    EVENT_MODE_BUTTON,
    EVENT_CAL_BUTTON
} app_event_t;

// Sub-steps used by CALIBRATING and RECORDING.
typedef enum {
    PHASE_WAIT_LETTER,          // RECORDING only: waiting for the letter key
    PHASE_COUNTDOWN_STRAIGHT,   // CALIBRATING: get into the pose
    PHASE_CAPTURE_STRAIGHT,     //              averaging
    PHASE_COUNTDOWN_BENT,
    PHASE_CAPTURE_BENT,
    PHASE_COUNTDOWN_POSE,       // RECORDING: get into the letter's pose
    PHASE_CAPTURE_POSE
} app_phase_t;

typedef struct {
    // Modules the app drives (owned by main.c)
    ads7830_t            *adc;
    flex_sensors_t       *flex;
    gesture_classifier_t *classifier;
    status_led_t         *led;
    glove_display_t      *display;
    imu_data_t           *imu;

    // Flick keys (space / period / Enter / backspace), ASL mode only
    flick_detector_t flick;

    // Air mouse (mouse mode)
    float    mouse_frac_x, mouse_frac_y;      // fractions of a count not sent yet
    int16_t  mouse_delay_x[MOUSE_DELAY_TICKS]; // movement waiting MOUSE_DELAY_TICKS
    int16_t  mouse_delay_y[MOUSE_DELAY_TICKS];
    uint8_t  mouse_delay_pos;
    uint8_t  mouse_buttons;                   // BLE_HID_BUTTON_* held now
    uint16_t mouse_freeze;                    // ticks the cursor stays frozen
    bool     mouse_clutch;                    // clutch finger bent: cursor paused
    bool     mouse_scroll;                    // scroll finger bent: tilt scrolls
    float    mouse_scroll_frac;               // fraction of a wheel step not sent yet
    float    mouse_gain;                      // cursor counts per degree (+/- keys)

    app_state_t state;
    app_state_t return_state;     // where CALIBRATING / RECORDING go back to
    app_event_t pending_event;    // from serial keys, used on the next tick

    // Countdown / capture
    app_phase_t phase;
    uint16_t    phase_ticks;
    uint16_t    captured;
    uint16_t    capture_failures;
    uint32_t    sum[NUM_FEATURES];
    uint8_t     straight[NUM_FINGERS];
    uint8_t     bent[NUM_FINGERS];
    char        record_letter;

    // IMU lost: everything stops until reset (see app_tick)
    bool     paused;
    uint32_t pause_ticks;

    // Output
    int      ble_state_shown;     // last ble_hid_state() printed, -1 = none yet
    bool     csv_output;
    bool     stream_output;
    uint16_t print_ticks;
    uint32_t failed_updates;
    char     typed[TYPED_TEXT_MAX + 1];
    uint16_t typed_len;

    // Display banner ("CAL DONE", "SAVED L", ...) shown until banner_until
    char            banner_big[11];
    char            banner_sub[22];
    absolute_time_t banner_until;
} app_t;

void app_setup(app_t *app, ads7830_t *adc, flex_sensors_t *flex, gesture_classifier_t *classifier,
               status_led_t *led, glove_display_t *display, imu_data_t *imu);

// Call once after the sensors (flex + IMU) are initialised.
void app_begin(app_t *app);

// Call every TICK_PERIOD_US with any button event from this tick.
void app_tick(app_t *app, app_event_t ev);

// Call with every character received over USB serial.
void app_handle_key(app_t *app, int key);

#endif
