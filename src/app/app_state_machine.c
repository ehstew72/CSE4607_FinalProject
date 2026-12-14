// app_state_machine.c - Top-level glove behaviour (diagram in app_state_machine.h)
#include "app_state_machine.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"

#define TICKS_PER_SECOND     (1000000 / TICK_PERIOD_US)
#define MAX_CAPTURE_FAILURES 20     // ADC failures before a capture gives up
#define PAUSE_REPEAT_TICKS   (5 * TICKS_PER_SECOND)   // repeat the "PAUSED" message every 5 s

// LED patterns (on ms, off ms)
#define LED_ASL_ON    500
#define LED_ASL_OFF   500    // slow even blink
#define LED_MOUSE_ON  100
#define LED_MOUSE_OFF 900    // short blip
#define LED_COUNT_ON  100
#define LED_COUNT_OFF 100    // fast blink: get into position
#define LED_WAIT_ON   250
#define LED_WAIT_OFF  250    // waiting for a key
#define LED_PAUSED    25     // rapid flicker (on = off = 25 ms) until reset: IMU lost

static const char *const DIR_NAMES[] = {   // imu_dir_t order (imu.h)
    "between", "up", "down", "away", "toward", "left", "right",
};

static const char *dir_name(imu_dir_t d)
{
    return ((unsigned)d < sizeof(DIR_NAMES) / sizeof(DIR_NAMES[0])) ? DIR_NAMES[d] : "?";
}

static char letter_or_dash(char c) { return (c == GESTURE_NONE) ? '-' : c; }

// Gravity component in m/s^2 -> 0..255 (0 = -1 g, 128 = 0, 255 = +1 g).
static uint8_t gravity_to_feature(float ms2)
{
    float g = ms2 / 9.81f;
    if (g < -1.0f) g = -1.0f;
    if (g >  1.0f) g =  1.0f;
    return (uint8_t)((g + 1.0f) * 127.5f + 0.5f);
}

// Forward declarations of the private helpers below.
static void enter_state(app_t *app, app_state_t next);
static void print_help(void);
static void print_csv_header(void);
static void update_display(app_t *app);

// -----------------------------------------------------------------------------

void app_setup(app_t *app, ads7830_t *adc, flex_sensors_t *flex, gesture_classifier_t *classifier,
               status_led_t *led, glove_display_t *display, imu_data_t *imu)
{
    memset(app, 0, sizeof(*app));
    app->adc        = adc;
    app->flex       = flex;
    app->classifier = classifier;
    app->led        = led;
    app->display    = display;
    app->imu        = imu;
    app->mouse_gain = MOUSE_COUNTS_PER_DEG;   // + / - keys change it

    app->state         = STATE_ASL_KEYBOARD;
    app->return_state  = STATE_ASL_KEYBOARD;
    app->pending_event = EVENT_NONE;
    app->phase         = PHASE_WAIT_LETTER;
    app->stream_output = true;
    app->banner_until  = nil_time;
    app->ble_state_shown = -1;
}

void app_begin(app_t *app)
{
    gesture_set_thresholds(app->classifier, GESTURE_MAX_DISTANCE, GESTURE_MARGIN_PERCENT, GESTURE_STABLE_TICKS);
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        gesture_set_weight(app->classifier, f, GESTURE_FINGER_WEIGHT);
    gesture_set_weight(app->classifier, FEAT_GRAV_X, GESTURE_GRAVITY_WEIGHT);
    gesture_set_weight(app->classifier, FEAT_GRAV_Y, GESTURE_GRAVITY_WEIGHT);
    gesture_set_weight(app->classifier, FEAT_GRAV_Z, GESTURE_GRAVITY_WEIGHT);
    flick_setup(&app->flick, FLICK_MIN_DPS, FLICK_END_DPS, FLICK_DOMINANCE_PERCENT,
                FLICK_MAX_TICKS, FLICK_COOLDOWN_TICKS);

    print_help();
    enter_state(app, STATE_ASL_KEYBOARD);
}

// -----------------------------------------------------------------------------
// State changes
// -----------------------------------------------------------------------------

static void enter_state(app_t *app, app_state_t next)
{
    // Remember which mode to come back to after calibration / recording.
    if ((next == STATE_CALIBRATING || next == STATE_RECORDING) &&
        (app->state == STATE_ASL_KEYBOARD || app->state == STATE_MOUSE))
        app->return_state = app->state;

    // Leaving mouse mode: let go of any button still held (no stuck drag).
    if (app->state == STATE_MOUSE && next != STATE_MOUSE && app->mouse_buttons) {
        app->mouse_buttons = 0;
        ble_hid_mouse_hold(0);
    }

    app->state       = next;
    app->phase_ticks = 0;

    switch (next) {
    case STATE_ASL_KEYBOARD:
        gesture_reset(app->classifier);
        flick_reset(&app->flick);
        status_led_set_pattern(app->led, LED_ASL_ON, LED_ASL_OFF);
        printf("# MODE: ASL KEYBOARD\n");
        if (app->csv_output)
            print_csv_header();
        break;

    case STATE_MOUSE:
        app->mouse_frac_x = app->mouse_frac_y = 0;
        memset(app->mouse_delay_x, 0, sizeof(app->mouse_delay_x));
        memset(app->mouse_delay_y, 0, sizeof(app->mouse_delay_y));
        app->mouse_buttons = 0;
        app->mouse_freeze  = 0;
        app->mouse_clutch  = false;
        app->mouse_scroll  = false;
        app->mouse_scroll_frac = 0;
        status_led_set_pattern(app->led, LED_MOUSE_ON, LED_MOUSE_OFF);
        printf("# MODE: MOUSE - point to move the cursor; bend %s = left button, %s = right button,\n"
               "#   bend %s = clutch (cursor stays put), bend %s + tilt up/down = scroll.\n"
               "#   + / - = cursor speed. Test keys: i/j/k/l = move, [ / ] = click\n",
               flex_finger_name(MOUSE_LEFT_FINGER), flex_finger_name(MOUSE_RIGHT_FINGER),
               flex_finger_name(MOUSE_CLUTCH_FINGER), flex_finger_name(MOUSE_SCROLL_FINGER));
        break;

    case STATE_CALIBRATING:
        app->phase = PHASE_COUNTDOWN_STRAIGHT;
        status_led_set_pattern(app->led, LED_COUNT_ON, LED_COUNT_OFF);
        printf("# --- Calibration (CAL button or 'c' again = cancel) ---\n");
        printf("# Fully EXTEND all five fingers and hold...\n");
        break;

    case STATE_RECORDING:
        app->phase = PHASE_WAIT_LETTER;
        status_led_set_pattern(app->led, LED_WAIT_ON, LED_WAIT_OFF);
        printf("# --- Record letter template ---\n");
        printf("# Type the letter to record (10 s; CAL button = cancel)...\n");
        break;
    }
}

static void show_banner(app_t *app, const char *big, const char *sub)
{
    snprintf(app->banner_big, sizeof(app->banner_big), "%s", big);
    snprintf(app->banner_sub, sizeof(app->banner_sub), "%s", sub);
    app->banner_until = make_timeout_time_ms(DISPLAY_BANNER_MS);
}

static void abort_to_previous(app_t *app, const char *message, const char *banner)
{
    printf("# %s\n", message);
    enter_state(app, app->return_state);
    status_led_flash(app->led, 25, 25, 1000);   // 1 s rapid flicker = error / cancelled
    show_banner(app, banner, "previous values kept");
}

// -----------------------------------------------------------------------------
// Helpers shared by the states
// -----------------------------------------------------------------------------

static void build_features(const app_t *app, uint8_t out[NUM_FEATURES])
{
    flex_get_filtered_all(app->flex, out);   // features 0-4
    out[FEAT_GRAV_X] = gravity_to_feature(app->imu->gravity.x);
    out[FEAT_GRAV_Y] = gravity_to_feature(app->imu->gravity.y);
    out[FEAT_GRAV_Z] = gravity_to_feature(app->imu->gravity.z);
}

// Result of a ble_hid_* call, for the serial monitor.
static const char *ble_result(bool queued)
{
    if (queued)                                return "sent";
    if (ble_hid_state() != BLE_HID_READY)      return "not sent - Bluetooth not connected";
    return "not sent - queue full";
}

static void type_letter(app_t *app, char letter)
{
    if (app->typed_len >= TYPED_TEXT_MAX)    // full: start a new line of text
        app->typed_len = 0;
    app->typed[app->typed_len++] = letter;
    app->typed[app->typed_len]   = '\0';

    // Lowercase: an uppercase letter would make ble_hid_type() hold Shift.
    bool sent = ble_hid_type((char)tolower((unsigned char)letter));
    printf("# KEY: %c    text: %s    (BLE: %s)\n", letter, app->typed, ble_result(sent));
}

// A flick key: space / period / Enter / backspace (see config.h FLICK_KEY_*).
// Edits the typed-text line the same way the computer's text box changes.
static void type_flick_key(app_t *app, char key)
{
    const char *name = (key == ' ')  ? "SPACE"
                     : (key == '\n') ? "ENTER"
                     : (key == '\b') ? "BACKSPACE"
                     : (key == '.')  ? "PERIOD" : "?";

    if (key == '\b') {
        if (app->typed_len > 0)
            app->typed[--app->typed_len] = '\0';
    } else if (key == '\n') {
        app->typed_len = 0;                  // Enter: the line is sent, start a new one
        app->typed[0]  = '\0';
    } else {
        if (app->typed_len >= TYPED_TEXT_MAX)
            app->typed_len = 0;
        app->typed[app->typed_len++] = key;
        app->typed[app->typed_len]   = '\0';
    }

    bool sent = ble_hid_type(key);
    printf("# KEY: %s    text: %s    (BLE: %s)\n", name, app->typed, ble_result(sent));
}

// Open hand = every finger at or under its FLICK_OPEN_MAX bend (config.h).
static bool hand_is_open(const app_t *app)
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        if (flex_get_filtered(app->flex, f) > FLICK_OPEN_MAX[f])
            return false;
    return true;
}

// Run the flick detector for one tick; type the key if a flick counted.
static void check_flick(app_t *app)
{
    flick_event_t ev;
    if (!flick_update(&app->flick, app->imu->tip_back_dps, app->imu->tip_thumb_dps,
                      hand_is_open(app), &ev))
        return;

    // One line per burst (accepted or not), for tuning config.h.
    printf("# FLICK %-5s peak back %+5.0f thumb %+5.0f deg/s, %u ticks -> %s",
           flick_dir_name(ev.dir), ev.peak_back_dps, ev.peak_thumb_dps, ev.ticks,
           flick_result_name(ev.result));
    if (ev.result == FLICK_REJECT_NOT_OPEN) {   // show which fingers were too bent
        static const char *const LABEL[NUM_FINGERS] = { "T", "I", "M", "R", "P" };
        printf(" (now:");
        for (uint8_t f = 0; f < NUM_FINGERS; f++)
            printf(" %s %u/%u", LABEL[f], flex_get_filtered(app->flex, f), FLICK_OPEN_MAX[f]);
        printf(")");
    }
    printf("\n");

    if (ev.result != FLICK_ACCEPTED)
        return;
    static const char KEYS[] = {
        [FLICK_BACK] = FLICK_KEY_BACK, [FLICK_PALM] = FLICK_KEY_PALM,
        [FLICK_THUMB] = FLICK_KEY_THUMB, [FLICK_PINKY] = FLICK_KEY_PINKY,
    };
    type_flick_key(app, KEYS[ev.dir]);
}

// Shared countdown: returns true when finished.
static bool countdown(app_t *app)
{
    if (app->phase_ticks % TICKS_PER_SECOND == 0)
        printf("#   %u...\n", (unsigned)((COUNTDOWN_TICKS - app->phase_ticks + TICKS_PER_SECOND - 1) / TICKS_PER_SECOND));
    return ++app->phase_ticks >= COUNTDOWN_TICKS;
}

static void start_capture(app_t *app, app_phase_t capture_phase)
{
    app->phase            = capture_phase;
    app->phase_ticks      = 0;
    app->captured         = 0;
    app->capture_failures = 0;
    for (uint8_t f = 0; f < NUM_FEATURES; f++)
        app->sum[f] = 0;
    status_led_set_pattern(app->led, 1, 0);   // solid on while capturing
    printf("#   capturing - keep holding\n");
}

// ---- ASL keyboard -----------------------------------------------------------
// Read -> Normalize -> Filter (in app_tick) -> distance -> closest -> threshold
// -> stable (+ IMU still) -> type the letter.
static void tick_asl(app_t *app, app_event_t ev, bool have_sample)
{
    if (ev == EVENT_MODE_BUTTON) { enter_state(app, STATE_MOUSE);       return; }
    if (ev == EVENT_CAL_BUTTON)  { enter_state(app, STATE_CALIBRATING); return; }
    if (!have_sample)
        return;

    if (FLICK_KEYS_ENABLED)
        check_flick(app);

    uint8_t features[NUM_FEATURES];
    build_features(app, features);

    bool allow_confirm = !GESTURE_REQUIRE_STILL || app->imu->still;
    if (gesture_update(app->classifier, features, allow_confirm) &&
        gesture_stable_letter(app->classifier) != GESTURE_NONE)
        type_letter(app, gesture_stable_letter(app->classifier));
}

// ---- Mouse --------------------------------------------------------------------
// Turning speed (deg/s) -> counts for one tick: dead zone, then
// acceleration (0 = off), then gain (counts per degree). Keeps the leftover fraction in *frac so slow,
// steady turns still move the cursor smoothly.
static int16_t rate_to_counts(float dps, float deadzone, float accel, float gain, float *frac)
{
    float mag = fabsf(dps) - deadzone;
    if (mag <= 0) {
        *frac = 0;                                   // still: drop leftovers, no creeping
        return 0;
    }
    if (accel > 0)
        mag *= 1.0f + mag / accel;
    float counts = mag * gain * (TICK_PERIOD_US / 1e6f);
    *frac += dps < 0 ? -counts : counts;
    int16_t whole = (int16_t)*frac;                  // towards zero
    *frac -= whole;
    return whole;
}

// Button state of one finger with hysteresis: down above PRESS, up below RELEASE.
static bool finger_button(const app_t *app, uint8_t finger, bool was_down)
{
    uint8_t bend = flex_get_filtered(app->flex, finger);
    return was_down ? bend > MOUSE_RELEASE_BEND : bend >= MOUSE_PRESS_BEND;
}

// Drop the movement still waiting in the delay buffer and hold the cursor
// still for a moment (bending a finger nudges the hand).
static void mouse_drop_and_freeze(app_t *app)
{
    memset(app->mouse_delay_x, 0, sizeof(app->mouse_delay_x));
    memset(app->mouse_delay_y, 0, sizeof(app->mouse_delay_y));
    app->mouse_frac_x = app->mouse_frac_y = 0;
    app->mouse_scroll_frac = 0;
    app->mouse_freeze = MOUSE_CLICK_FREEZE_TICKS;
}

static void tick_mouse(app_t *app, app_event_t ev, bool have_sample)
{
    if (ev == EVENT_MODE_BUTTON) { enter_state(app, STATE_ASL_KEYBOARD); return; }
    if (ev == EVENT_CAL_BUTTON)  { enter_state(app, STATE_CALIBRATING);  return; }

    // Buttons (only with a fresh flex sample).
    if (have_sample) {
        uint8_t b = 0;
        if (finger_button(app, MOUSE_LEFT_FINGER,  app->mouse_buttons & BLE_HID_BUTTON_LEFT))
            b |= BLE_HID_BUTTON_LEFT;
        if (finger_button(app, MOUSE_RIGHT_FINGER, app->mouse_buttons & BLE_HID_BUTTON_RIGHT))
            b |= BLE_HID_BUTTON_RIGHT;
        if (b != app->mouse_buttons) {
            // Press or release: drop the nudge from bending the finger.
            mouse_drop_and_freeze(app);
            printf("# MOUSE buttons: left %s, right %s\n",
                   (b & BLE_HID_BUTTON_LEFT) ? "DOWN" : "up", (b & BLE_HID_BUTTON_RIGHT) ? "DOWN" : "up");
            app->mouse_buttons = b;
        }
        app->mouse_clutch = flex_get_filtered(app->flex, MOUSE_CLUTCH_FINGER) >= MOUSE_CLUTCH_BEND;

        uint8_t sb = flex_get_filtered(app->flex, MOUSE_SCROLL_FINGER);
        bool scroll = app->mouse_scroll ? sb > MOUSE_SCROLL_RELEASE_BEND
                                        : sb >= MOUSE_SCROLL_PRESS_BEND;
        if (scroll != app->mouse_scroll) {
            mouse_drop_and_freeze(app);
            printf("# MOUSE scroll %s\n", scroll ? "ON (tilt up/down to scroll)" : "off");
            app->mouse_scroll = scroll;
        }
    }
    ble_hid_mouse_hold(app->mouse_buttons);   // sends only on change; retries until connected

    // Movement for this tick (zero while frozen, clutched or scrolling).
    int16_t dx = 0, dy = 0;
    if (app->mouse_freeze > 0) {
        app->mouse_freeze--;
        app->mouse_frac_x = app->mouse_frac_y = 0;
        app->mouse_scroll_frac = 0;
    } else if (app->mouse_clutch) {
        // paused
    } else if (app->mouse_scroll) {
        int16_t steps = rate_to_counts(app->imu->point_up_dps, MOUSE_SCROLL_DEADZONE_DPS, 0,
                                       MOUSE_SCROLL_STEPS_PER_DEG, &app->mouse_scroll_frac);
        if (MOUSE_SCROLL_INVERT)
            steps = (int16_t)-steps;
        if (steps)
            ble_hid_mouse_scroll(steps);             // tilt up = wheel up
    } else {
        dx = rate_to_counts(app->imu->point_right_dps, MOUSE_DEADZONE_DPS, MOUSE_ACCEL_DPS,
                            app->mouse_gain, &app->mouse_frac_x);
        dy = rate_to_counts(app->imu->point_up_dps,    MOUSE_DEADZONE_DPS, MOUSE_ACCEL_DPS,
                            app->mouse_gain, &app->mouse_frac_y);
        if (!MOUSE_INVERT_Y)
            dy = (int16_t)-dy;                       // screen y grows downward
    }

    // Send the movement from MOUSE_DELAY_TICKS ago, queue this tick's.
    uint8_t i = app->mouse_delay_pos;
    int16_t out_x = app->mouse_delay_x[i], out_y = app->mouse_delay_y[i];
    app->mouse_delay_x[i] = dx;
    app->mouse_delay_y[i] = dy;
    app->mouse_delay_pos  = (uint8_t)((i + 1) % MOUSE_DELAY_TICKS);
    if (out_x || out_y)
        ble_hid_mouse_move(out_x, out_y);
}

// ---- Calibration -------------------------------------------------------------
static void finish_calibration(app_t *app)
{
    // Every finger must have moved at least FLEX_MIN_CALIBRATION_SPAN counts.
    // Apply all five or none, so a bad attempt never leaves a mix.
    bool all_valid = true;
    printf("# Measured (straight, bent):\n");
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        bool ok = flex_is_valid_span(app->straight[f], app->bent[f]);
        all_valid = all_valid && ok;
        printf("#   %-6s straight=%3u  bent=%3u  %s\n", flex_finger_name(f),
               app->straight[f], app->bent[f], ok ? "" : "<-- barely moved");
    }

    if (!all_valid) {
        abort_to_previous(app, "ERROR: a finger barely moved. Previous calibration kept.", "CAL FAILED");
        return;
    }

    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        flex_set_calibration(app->flex, f, app->straight[f], app->bent[f]);
    flex_reseed_filters(app->flex);          // filtered values jump straight to the new scale
    flex_print_calibration(app->flex);
    printf("# Calibration done - you can relax your hand.\n");

    enter_state(app, app->return_state);
    status_led_flash(app->led, 1, 0, 1000);  // solid 1 s = done
    show_banner(app, "CAL DONE", "relax your hand");
}

static void tick_calibration(app_t *app, app_event_t ev, bool have_sample)
{
    if (ev == EVENT_CAL_BUTTON) {
        abort_to_previous(app, "Calibration cancelled - previous calibration kept.", "CANCELLED");
        return;
    }
    // MODE button is ignored while calibrating.

    switch (app->phase) {
    case PHASE_COUNTDOWN_STRAIGHT:
        if (countdown(app))
            start_capture(app, PHASE_CAPTURE_STRAIGHT);
        break;

    case PHASE_COUNTDOWN_BENT:
        if (countdown(app))
            start_capture(app, PHASE_CAPTURE_BENT);
        break;

    case PHASE_CAPTURE_STRAIGHT:
    case PHASE_CAPTURE_BENT:
        if (!have_sample) {
            if (++app->capture_failures > MAX_CAPTURE_FAILURES)
                abort_to_previous(app, "ERROR: ADC read failed during calibration. Previous calibration kept.", "ADC ERROR");
            return;
        }
        for (uint8_t f = 0; f < NUM_FINGERS; f++)
            app->sum[f] += flex_get_raw(app->flex, f);   // calibration uses RAW readings
        if (++app->captured < CAPTURE_TICKS)
            return;

        if (app->phase == PHASE_CAPTURE_STRAIGHT) {
            for (uint8_t f = 0; f < NUM_FINGERS; f++)
                app->straight[f] = (uint8_t)((app->sum[f] + app->captured / 2) / app->captured);
            app->phase       = PHASE_COUNTDOWN_BENT;
            app->phase_ticks = 0;
            status_led_set_pattern(app->led, LED_COUNT_ON, LED_COUNT_OFF);
            printf("# Now fully BEND all five fingers and hold...\n");
        } else {
            for (uint8_t f = 0; f < NUM_FINGERS; f++)
                app->bent[f] = (uint8_t)((app->sum[f] + app->captured / 2) / app->captured);
            finish_calibration(app);
        }
        break;

    default:
        break;
    }
}

// ---- Template recording -------------------------------------------------------
static void finish_recording(app_t *app)
{
    uint8_t v[NUM_FEATURES];
    for (uint8_t f = 0; f < NUM_FEATURES; f++)
        v[f] = (uint8_t)((app->sum[f] + app->captured / 2) / app->captured);

    if (!gesture_set_template(app->classifier, app->record_letter, v)) {
        abort_to_previous(app, "ERROR: template table full - nothing recorded.", "TABLE FULL");
        return;
    }

    printf("# Recorded %c (active now, lost on reset). Paste into GESTURE_TEMPLATES in config.h:\n",
           app->record_letter);
    printf("#     { '%c', { %3u, %3u, %3u, %3u, %3u,  %3u, %3u, %3u } },\n",
           app->record_letter, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);

    enter_state(app, app->return_state);
    status_led_flash(app->led, 1, 0, 1000);
    char big[11];
    snprintf(big, sizeof(big), "SAVED %c", app->record_letter);
    show_banner(app, big, "until reset - paste");
}

static void tick_recording(app_t *app, app_event_t ev, bool have_sample)
{
    if (ev == EVENT_CAL_BUTTON) {
        abort_to_previous(app, "Recording cancelled - nothing recorded.", "CANCELLED");
        return;
    }

    switch (app->phase) {
    case PHASE_WAIT_LETTER:                 // the letter arrives through app_handle_key()
        if (++app->phase_ticks >= RECORD_WAIT_TICKS)
            abort_to_previous(app, "Timed out - nothing recorded.", "TIMED OUT");
        break;

    case PHASE_COUNTDOWN_POSE:
        if (countdown(app))
            start_capture(app, PHASE_CAPTURE_POSE);
        break;

    case PHASE_CAPTURE_POSE: {
        if (!have_sample) {
            if (++app->capture_failures > MAX_CAPTURE_FAILURES)
                abort_to_previous(app, "ERROR: ADC read failed - nothing recorded.", "ADC ERROR");
            return;
        }
        // Record exactly what the classifier sees: filtered fingers + gravity.
        uint8_t features[NUM_FEATURES];
        build_features(app, features);
        for (uint8_t f = 0; f < NUM_FEATURES; f++)
            app->sum[f] += features[f];
        if (++app->captured >= CAPTURE_TICKS)
            finish_recording(app);
        break;
    }

    default:
        break;
    }
}

// -----------------------------------------------------------------------------
// Output
// -----------------------------------------------------------------------------

static void print_help(void)
{
    printf("# ---------------------------------------------------------------\n");
    printf("# Buttons: MODE (GP%u) = ASL <-> mouse, CAL (GP%u) = calibrate/cancel\n",
           MODE_BUTTON_PIN, CAL_BUTTON_PIN);
    printf("# Keys: m = mode, c = calibrate, r = record letter (ASL), t = templates,\n");
    printf("#       p = calibration, x = clear text, o = text/CSV, s = pause stream,\n");
    printf("#       z = zero IMU heading, h = this help\n");
    printf("# Mouse mode: point to move; bend index = left, middle = right, pinky = clutch,\n");
    printf("#   thumb = scroll (tilt up/down). + / - = cursor speed.\n");
    printf("#   Test keys: i/j/k/l = up/left/down/right, [ / ] = left/right click\n");
    printf("# ASL line: finger raw/norm/filt | best dist  runner-up dist -> accepted [stable] | IMU [OPEN]\n");
    printf("# Flick keys (ASL, hand OPEN): back of hand = '.', palm side = Enter,\n");
    printf("#   thumb side = Backspace, pinky side = space\n");
    printf("# ---------------------------------------------------------------\n");
}

static void print_csv_header(void)
{
    printf("time_ms,"
           "raw_thumb,raw_index,raw_middle,raw_ring,raw_pinky,"
           "norm_thumb,norm_index,norm_middle,norm_ring,norm_pinky,"
           "filt_thumb,filt_index,filt_middle,filt_ring,filt_pinky,"
           "grav_x,grav_y,grav_z,still,"
           "best_letter,best_dist,accepted_letter,stable_letter\n");
}

static void print_asl_line(const app_t *app)
{
    const gesture_match_t *m = gesture_last_match(app->classifier);
    const flex_sensors_t  *flex = app->flex;
    uint8_t features[NUM_FEATURES];
    build_features(app, features);

    if (app->csv_output) {
        // Letters as ASCII codes (76 = 'L', 0 = none) so every column is numeric.
        printf("%lu", (unsigned long)to_ms_since_boot(get_absolute_time()));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flex_get_raw(flex, f));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flex_get_normalized(flex, f));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flex_get_filtered(flex, f));
        printf(",%u,%u,%u,%u", features[FEAT_GRAV_X], features[FEAT_GRAV_Y], features[FEAT_GRAV_Z],
               (unsigned)app->imu->still);
        printf(",%u,%lu,%u,%u\n", (unsigned)m->best, (unsigned long)m->best_distance,
               (unsigned)m->accepted, (unsigned)gesture_stable_letter(app->classifier));
        return;
    }

    static const char *const LABEL[NUM_FINGERS] = { "T", "I", "M", "R", "P" };
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        printf("%s %3u/%3u/%3u ", LABEL[f],
               flex_get_raw(flex, f), flex_get_normalized(flex, f), flex_get_filtered(flex, f));

    printf("| %c %6lu  %c %6lu -> %c [%c]",
           letter_or_dash(m->best), (unsigned long)m->best_distance,
           letter_or_dash(m->runner_up),
           (unsigned long)(m->runner_up_distance == UINT32_MAX ? 0 : m->runner_up_distance),
           letter_or_dash(m->accepted), letter_or_dash(gesture_stable_letter(app->classifier)));

    printf(" | g %3u %3u %3u %s%s\n", features[FEAT_GRAV_X], features[FEAT_GRAV_Y],
           features[FEAT_GRAV_Z], app->imu->still ? "still" : "MOVING",
           hand_is_open(app) ? " OPEN" : "");
}

static void print_mouse_line(const app_t *app)
{
    const flex_sensors_t *flex = app->flex;
    const imu_data_t *imu = app->imu;
    printf("MOUSE  point right %+6.1f up %+6.1f deg/s  %s%s%s%s%s  speed %.1f  palm %-7s fingers %-7s  flex filt %3u %3u %3u %3u %3u\n",
           imu->point_right_dps, imu->point_up_dps,
           (app->mouse_buttons & BLE_HID_BUTTON_LEFT) ? "L" : "-",
           (app->mouse_buttons & BLE_HID_BUTTON_RIGHT) ? "R" : "-",
           app->mouse_clutch ? " CLUTCH" : "", app->mouse_scroll ? " SCROLL" : "",
           app->mouse_freeze ? " FREEZE" : "", (double)app->mouse_gain,
           dir_name(imu->pose.palm), dir_name(imu->pose.fingers),
           flex_get_filtered(flex, THUMB), flex_get_filtered(flex, INDEX), flex_get_filtered(flex, MIDDLE),
           flex_get_filtered(flex, RING), flex_get_filtered(flex, PINKY));
}

// -----------------------------------------------------------------------------
// Tick: called every 10 ms
// -----------------------------------------------------------------------------

// Print the Bluetooth state whenever it changes.
static void report_ble_state(app_t *app)
{
    static const char *const TEXT[] = {
        [BLE_HID_ADVERTISING] = "advertising as \"ASL Glove\" - pair it in the computer's Bluetooth settings",
        [BLE_HID_CONNECTING]  = "connected, pairing...",
        [BLE_HID_READY]       = "ready - letters are typed on the computer",
    };
    ble_hid_state_t state = ble_hid_state();
    if ((int)state == app->ble_state_shown)
        return;
    app->ble_state_shown = (int)state;
    printf("# BLE: %s\n", TEXT[state]);
}

// IMU lost: nothing runs and nothing is sent until the glove is reset (no
// reconnecting). The message repeats so it is seen whenever the monitor opens.
static void tick_paused(app_t *app)
{
    if (!app->paused) {
        app->paused      = true;
        app->pause_ticks = 0;
        status_led_set_pattern(app->led, LED_PAUSED, LED_PAUSED);
    }
    if (app->pause_ticks++ % PAUSE_REPEAT_TICKS == 0)
        printf("# IMU stopped responding - glove PAUSED (no letters, no Bluetooth input). "
               "Check the IMU wiring, then reset the glove.\n");
    update_display(app);
}

void app_tick(app_t *app, app_event_t ev)
{
    report_ble_state(app);

    // Once paused, stay paused until reset, even if the IMU comes back.
    if (app->paused || !imu_alive(app->imu)) {
        app->pending_event = EVENT_NONE;
        tick_paused(app);
        return;
    }

    // A key pressed since the last tick counts like a button.
    if (ev == EVENT_NONE)
        ev = app->pending_event;
    app->pending_event = EVENT_NONE;

    // Read all five flex sensors (raw -> normalised -> filtered) every tick,
    // whatever the state, so the filters are always up to date.
    bool have_sample = flex_update(app->flex);
    if (!have_sample)
        app->failed_updates++;

    switch (app->state) {
    case STATE_ASL_KEYBOARD: tick_asl(app, ev, have_sample);         break;
    case STATE_MOUSE:        tick_mouse(app, ev, have_sample);       break;
    case STATE_CALIBRATING:  tick_calibration(app, ev, have_sample); break;
    case STATE_RECORDING:    tick_recording(app, ev, have_sample);   break;
    }

    // 10 Hz reading stream (only in the two modes, not during calibration).
    if (++app->print_ticks >= PRINT_EVERY_TICKS) {
        app->print_ticks = 0;
        if (app->failed_updates > 0) {
            printf("# ADC read failed %lu time(s) (total I2C failures: %lu)\n",
                   (unsigned long)app->failed_updates, (unsigned long)app->adc->failure_count);
            app->failed_updates = 0;
        }
        if (app->stream_output) {
            if (app->state == STATE_ASL_KEYBOARD) print_asl_line(app);
            else if (app->state == STATE_MOUSE)   print_mouse_line(app);
        }
    }

    update_display(app);
}

// -----------------------------------------------------------------------------
// Serial keys
// -----------------------------------------------------------------------------

void app_handle_key(app_t *app, int key)
{
    // While paused only the help works.
    if (app->paused && key != 'h' && key != '?')
        return;

    // Mouse mode: test the Bluetooth mouse from the serial monitor.
    if (app->state == STATE_MOUSE) {
        int dx = 0, dy = 0;
        uint8_t click = 0;
        switch (key) {
        case 'i': dy = -MOUSE_TEST_STEP;           break;
        case 'k': dy =  MOUSE_TEST_STEP;           break;
        case 'j': dx = -MOUSE_TEST_STEP;           break;
        case 'l': dx =  MOUSE_TEST_STEP;           break;
        case '[': click = BLE_HID_BUTTON_LEFT;     break;
        case ']': click = BLE_HID_BUTTON_RIGHT;    break;
        case '+': case '=': case '-': case '_': {
            float g = (key == '+' || key == '=') ? app->mouse_gain * MOUSE_GAIN_STEP
                                                 : app->mouse_gain / MOUSE_GAIN_STEP;
            if (g < MOUSE_GAIN_MIN) g = MOUSE_GAIN_MIN;
            if (g > MOUSE_GAIN_MAX) g = MOUSE_GAIN_MAX;
            app->mouse_gain = g;
            printf("# MOUSE speed: %.1f counts/deg (startup %.1f; set MOUSE_COUNTS_PER_DEG to keep it)\n",
                   (double)g, (double)MOUSE_COUNTS_PER_DEG);
            return;
        }
        default: break;
        }
        if (dx || dy || click) {
            bool sent = click ? ble_hid_mouse_click(click) : ble_hid_mouse_move(dx, dy);
            printf("# BLE mouse: %s\n", ble_result(sent));
            return;
        }
    }

    // While recording waits for its letter, the next printable key is the letter.
    if (app->state == STATE_RECORDING && app->phase == PHASE_WAIT_LETTER) {
        if (key <= ' ' || key >= 127)        // ignore Enter / spaces from the serial monitor
            return;
        char letter = (key >= 'a' && key <= 'z') ? (char)(key - 'a' + 'A') : (char)key;
        if (letter < 'A' || letter > 'Z') {
            abort_to_previous(app, "Not a letter - nothing recorded.", "NOT LETTER");
            return;
        }
        app->record_letter = letter;
        app->phase         = PHASE_COUNTDOWN_POSE;
        app->phase_ticks   = 0;
        status_led_set_pattern(app->led, LED_COUNT_ON, LED_COUNT_OFF);
        printf("# Form the letter %c and hold...\n", letter);
        return;
    }

    switch (key) {
    case 'c': app->pending_event = EVENT_CAL_BUTTON;  break;   // same as the CAL button
    case 'm': app->pending_event = EVENT_MODE_BUTTON; break;   // same as the MODE button

    case 'r':
        if (app->state == STATE_ASL_KEYBOARD)
            enter_state(app, STATE_RECORDING);
        else
            printf("# 'r' only works in ASL keyboard mode\n");
        break;

    case 'o':
        app->csv_output = !app->csv_output;
        printf("# Output format: %s\n", app->csv_output ? "CSV" : "text");
        if (app->csv_output)
            print_csv_header();
        break;

    case 's':
        app->stream_output = !app->stream_output;
        printf("# Reading stream %s\n", app->stream_output ? "on" : "paused (KEY lines still print)");
        break;

    case 'p': flex_print_calibration(app->flex);        break;
    case 't': gesture_print_templates(app->classifier); break;

    case 'x':
        app->typed_len = 0;
        app->typed[0]  = '\0';
        printf("# Typed text cleared\n");
        break;

    case 'z':
        printf("# IMU heading %s\n", imu_zero_heading(app->imu) ? "zeroed" : "NOT zeroed (fingers vertical)");
        break;

    case 'h':
    case '?':
        print_help();
        break;

    default:
        break;
    }
}

// -----------------------------------------------------------------------------
// Display: describe what should be on screen; glove_display draws it
// -----------------------------------------------------------------------------

static uint8_t seconds_left(const app_t *app)
{
    if (app->phase_ticks >= COUNTDOWN_TICKS)
        return 0;
    return (uint8_t)((COUNTDOWN_TICKS - app->phase_ticks + TICKS_PER_SECOND - 1) / TICKS_PER_SECOND);
}

static void update_display(app_t *app)
{
    display_model_t m;
    memset(&m, 0, sizeof(m));   // every byte set, so models compare cleanly

    // Top-right status: "BT" once Bluetooth is ready ("--" before), then IMU still / moving.
    char imu_status[8];
    snprintf(imu_status, sizeof(imu_status), "%s %s",
             ble_hid_state() == BLE_HID_READY ? "BT" : "--", app->imu->still ? "IMU" : "MOVE");

    // IMU lost: one fixed screen until reset.
    if (app->paused) {
        m.screen = SCREEN_BANNER;
        snprintf(m.big, sizeof(m.big), "PAUSED");
        snprintf(m.sub, sizeof(m.sub), "IMU lost - reset");
        glove_display_update(app->display, &m);
        return;
    }

    // A result banner ("CAL DONE", "SAVED L", ...) covers the screen briefly.
    if (!is_nil_time(app->banner_until) && !time_reached(app->banner_until)) {
        m.screen = SCREEN_BANNER;
        snprintf(m.big, sizeof(m.big), "%s", app->banner_big);
        snprintf(m.sub, sizeof(m.sub), "%s", app->banner_sub);
        glove_display_update(app->display, &m);
        return;
    }

    switch (app->state) {
    case STATE_ASL_KEYBOARD: {
        m.screen = SCREEN_ASL;
        snprintf(m.title, sizeof(m.title), "ASL KEYBOARD");
        snprintf(m.status, sizeof(m.status), "%s", imu_status);

        const gesture_match_t *match = gesture_last_match(app->classifier);
        m.letter = match->accepted;
        if (match->accepted == GESTURE_NONE)
            m.letter_state = 0;
        else
            m.letter_state = (gesture_stable_letter(app->classifier) == match->accepted) ? 2 : 1;

        // Match bar, in 10% steps so small jitter does not redraw the screen.
        uint32_t pct = 0;
        if (match->best != GESTURE_NONE && match->best_distance < GESTURE_MAX_DISTANCE)
            pct = 100 - (uint32_t)((uint64_t)match->best_distance * 100 / GESTURE_MAX_DISTANCE);
        m.match_percent = (uint8_t)(pct / 10 * 10);

        // Last 20 typed characters + a cursor.
        const char *tail = app->typed + (app->typed_len > 20 ? app->typed_len - 20 : 0);
        snprintf(m.typed, sizeof(m.typed), "%.20s_", tail);
        break;
    }

    case STATE_MOUSE:
        m.screen = SCREEN_MOUSE;
        snprintf(m.title, sizeof(m.title), "MOUSE");
        snprintf(m.status, sizeof(m.status), "%s", imu_status);
        snprintf(m.big, sizeof(m.big), "MOUSE MODE");
        snprintf(m.sub,  sizeof(m.sub),  "left %s  right %s",
                 (app->mouse_buttons & BLE_HID_BUTTON_LEFT) ? "DOWN" : "up",
                 (app->mouse_buttons & BLE_HID_BUTTON_RIGHT) ? "DOWN" : "up");
        snprintf(m.sub2, sizeof(m.sub2), "%s", app->mouse_clutch ? "CLUTCH (paused)" :
                 app->mouse_scroll ? "SCROLL: tilt" : "point to move");
        break;

    case STATE_CALIBRATING:
        m.screen = SCREEN_CALIBRATING;
        snprintf(m.title, sizeof(m.title), "CALIBRATE");
        snprintf(m.hint, sizeof(m.hint), "CAL btn = cancel");
        switch (app->phase) {
        case PHASE_COUNTDOWN_STRAIGHT:
            snprintf(m.status, sizeof(m.status), "1/2");
            snprintf(m.big, sizeof(m.big), "EXTEND");
            snprintf(m.sub, sizeof(m.sub), "all fingers straight");
            m.countdown = seconds_left(app);
            break;
        case PHASE_CAPTURE_STRAIGHT:
            snprintf(m.status, sizeof(m.status), "1/2");
            snprintf(m.big, sizeof(m.big), "HOLD");
            snprintf(m.sub, sizeof(m.sub), "capturing straight");
            break;
        case PHASE_COUNTDOWN_BENT:
            snprintf(m.status, sizeof(m.status), "2/2");
            snprintf(m.big, sizeof(m.big), "MAKE FIST");
            snprintf(m.sub, sizeof(m.sub), "bend all fingers");
            m.countdown = seconds_left(app);
            break;
        case PHASE_CAPTURE_BENT:
            snprintf(m.status, sizeof(m.status), "2/2");
            snprintf(m.big, sizeof(m.big), "HOLD");
            snprintf(m.sub, sizeof(m.sub), "capturing fist");
            break;
        default:
            break;
        }
        break;

    case STATE_RECORDING:
        m.screen = SCREEN_RECORDING;
        snprintf(m.title, sizeof(m.title), "RECORD LETTER");
        snprintf(m.hint, sizeof(m.hint), "CAL btn = cancel");
        switch (app->phase) {
        case PHASE_WAIT_LETTER:
            snprintf(m.big, sizeof(m.big), "TYPE KEY");
            snprintf(m.sub, sizeof(m.sub), "letter on keyboard");
            break;
        case PHASE_COUNTDOWN_POSE:
            snprintf(m.big, sizeof(m.big), "FORM %c", app->record_letter);
            snprintf(m.sub, sizeof(m.sub), "get into position");
            m.countdown = seconds_left(app);
            break;
        case PHASE_CAPTURE_POSE:
            snprintf(m.big, sizeof(m.big), "HOLD %c", app->record_letter);
            snprintf(m.sub, sizeof(m.sub), "capturing");
            break;
        default:
            break;
        }
        break;
    }

    glove_display_update(app->display, &m);
}
