// main.cpp - Flex sensor ASL letter recognition for the glove
//
// Samples all five flex sensors at 100 Hz on the ADS7830, classifies the
// filtered values against letter templates (currently L, V, W), and prints
// "# LETTER: X" when a letter is held steadily. Raw, normalised and filtered
// values are also streamed over USB serial at a lower rate.
//
// Calibration button (works without a serial connection):
//   Press the button on GP15 (physical pin 20 -> GND on physical pin 18).
//   LED fast blink = get into position, solid 1 s = done, flicker = error.
//
// Serial keys (optional, when connected over USB):
//   c  run calibration (same as the button)
//   o  switch output between readable text and CSV
//   p  print the current calibration
//   r  record a letter template: press r, then the letter, then hold the pose
//   t  print the letter templates (paste-ready)
//   s  pause/resume the 10 Hz reading stream (LETTER lines always print)
//
// In CSV mode every non-data line starts with '#', so MATLAB/Python can skip
// them as comments (e.g. numpy.loadtxt(..., comments='#')). The letter columns
// hold ASCII codes (76 = 'L', 86 = 'V', 87 = 'W', 0 = none) so every column is numeric.

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "pico/cyw43_arch.h"
#include "ADS7830.h"
#include "FlexSensors.h"
#include "GestureClassifier.h"

// ---- I2C bus (shared with the BNO085 at 0x4A) -------------------------------
#define I2C_PORT        i2c0
#define I2C_SDA         16          // Pico pin 21
#define I2C_SCL         17          // Pico pin 22
#define I2C_BAUD        (400 * 1000) // same rate the BNO085 driver uses

// ---- Timing -------------------------------------------------------------------
#define SAMPLE_PERIOD_US   10000    // 100 Hz sensor update
#define PRINT_PERIOD_US    100000   // 10 Hz serial output
#define LED_PERIOD_US      500000   // heartbeat blink

#define CALIBRATION_SAMPLES     50  // samples averaged per calibration pose (~0.5 s)
#define CALIBRATION_COUNTDOWN_S 3   // seconds to get into each pose before capturing

// ---- Calibration button -----------------------------------------------------
// Momentary button between GP15 (physical pin 20) and GND (physical pin 18).
// The internal pull-up holds the pin at 1; pressing the button pulls it to 0.
#define CAL_BUTTON_PIN          15
#define BUTTON_DEBOUNCE_SAMPLES 3   // must read "pressed" 3 samples in a row (3 x 10 ms = 30 ms)

// ---- Flex sensor configuration -----------------------------------------------
// ADC input used by each finger, in Finger order (THUMB, INDEX, MIDDLE, RING, PINKY).
// Wiring (right hand): A0 = pinky, A1 = ring, A2 = middle, A3 = index, A4 = thumb.
//                                                  THUMB INDEX MIDDLE RING PINKY
static const uint8_t FINGER_CHANNELS[NUM_FINGERS] = {   4,    3,     2,    1,    0 };

// Hard-coded calibration { straight, bent } per finger. {0, 255} = uncalibrated
// (normalised output equals the raw reading). Press 'c' to calibrate, then paste
// the printed values here so they load on every boot.
//
// Temporary shared calibration (measured: straight 93-109, bent 168-192 across
// all fingers). Uses the highest straight and lowest bent value so every finger
// reaches 0 when extended and 255 when bent. Replace with per-finger values
// from the 'c' calibration printout when the glove build is final.
static const FlexCalibration FLEX_CALIBRATION[NUM_FINGERS] = {
    { 109, 168 },   // THUMB
    { 109, 168 },   // INDEX
    { 109, 168 },   // MIDDLE
    { 109, 168 },   // RING
    { 109, 168 },   // PINKY
};

// ---- Letter recognition ------------------------------------------------------
// Templates in normalised units: 0 = finger extended, 255 = fully bent.
// These starting values are estimates from the handshapes. Replace them with
// recorded ones: press 'r', then the letter, hold the pose, and paste the
// printed line here (or press 't' to print the whole table).
static const GestureTemplate GESTURE_TEMPLATES[] = {
    //       THUMB INDEX MIDDLE RING PINKY
    { 'L', {    0,    0,   255,  255,  255 } },   // thumb + index out
    { 'V', {  200,    0,     0,  255,  255 } },   // index + middle out, thumb over ring/pinky
    { 'W', {  200,    0,     0,    0,  255 } },   // index + middle + ring out, thumb over pinky
};

// Squared-distance threshold. 20000 allows an average error of about 63
// counts (25%) per finger: sqrt(20000 / 5) = 63. Lower = stricter.
#define GESTURE_MAX_DISTANCE    20000
// The runner-up letter must be at least this % as far as the best match (200 = 2x).
#define GESTURE_MARGIN_PERCENT  200
// Same result for this many samples in a row before it counts (30 x 10 ms = 0.3 s).
#define GESTURE_STABLE_SAMPLES  30

static ADS7830     adc(I2C_PORT, ADS7830::DEFAULT_ADDRESS);
static FlexSensors flexSensors(adc, FINGER_CHANNELS);
static GestureClassifier classifier(GESTURE_TEMPLATES,
                                    sizeof(GESTURE_TEMPLATES) / sizeof(GESTURE_TEMPLATES[0]));

static bool csvOutput    = false;
static bool streamOutput = true;

// -----------------------------------------------------------------------------

// Sets up the shared I2C bus once. Other I2C drivers (ADS7830, BNO085) reuse it.
static void initI2CBus()
{
    i2c_init(I2C_PORT, I2C_BAUD);
    gpio_set_function(I2C_SDA, GPIO_FUNC_I2C);
    gpio_set_function(I2C_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA);
    gpio_pull_up(I2C_SCL);
}

// Non-blocking periodic timer. Returns true once per period.
// If the loop fell far behind (e.g. during calibration), it restarts the
// schedule instead of firing many times in a row to catch up.
static bool periodElapsed(absolute_time_t &next, uint32_t period_us)
{
    if (!time_reached(next))
        return false;
    next = delayed_by_us(next, period_us);
    if (time_reached(next))
        next = make_timeout_time_us(period_us);
    return true;
}

static void initCalibrationButton()
{
    gpio_init(CAL_BUTTON_PIN);
    gpio_set_dir(CAL_BUTTON_PIN, GPIO_IN);
    gpio_pull_up(CAL_BUTTON_PIN);
}

// Call once per sample period. Returns true ONCE per press, after the button
// has read "pressed" for BUTTON_DEBOUNCE_SAMPLES samples in a row.
//
// Debouncing: a mechanical button's contacts bounce for a few milliseconds,
// which would otherwise look like several presses. Requiring 30 ms of steady
// "pressed" readings ignores the bounce. The button must be released before
// it can trigger again, so holding it down only starts calibration once.
static bool calibrationButtonPressed()
{
    static uint8_t pressedCount = 0;
    static bool    alreadyHandled = false;

    bool pressed = !gpio_get(CAL_BUTTON_PIN);   // pulled to GND = 0 = pressed

    if (!pressed) {
        pressedCount   = 0;
        alreadyHandled = false;
        return false;
    }

    if (pressedCount < BUTTON_DEBOUNCE_SAMPLES)
        pressedCount++;

    if (pressedCount >= BUTTON_DEBOUNCE_SAMPLES && !alreadyHandled) {
        alreadyHandled = true;
        return true;
    }
    return false;
}

// Blink the LED `count` times. Used for calibration cues only (blocking).
static void blinkLed(uint8_t count, uint32_t on_ms, uint32_t off_ms)
{
    for (uint8_t i = 0; i < count; i++) {
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);
        sleep_ms(on_ms);
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
        sleep_ms(off_ms);
    }
}

// Gives the user time to get into position: prints a countdown and blinks the
// LED quickly. No key press is needed, so this also works without a keyboard.
static void countdown(uint8_t seconds)
{
    for (uint8_t s = seconds; s > 0; s--) {
        printf("#   %u...\n", s);
        blinkLed(5, 100, 100);   // 5 blinks = 1 second
    }
}

// LED signals at the end of calibration (visible without a serial monitor).
static void signalCalibrationDone()  { cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1); sleep_ms(1000); }
static void signalCalibrationError() { blinkLed(20, 25, 25); }   // 1 s rapid flicker

// Timed calibration: extend -> capture -> bend -> capture.
// Sampling pauses while this runs (~8 s total).
// If calibration fails, puts back the calibration that was in use before.
static void restoreCalibration(const FlexCalibration previous[NUM_FINGERS])
{
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        flexSensors.setCalibration(f, previous[f].straight, previous[f].bent);
}

// After anything that pauses sampling or changes the calibration: restart the
// filters at a fresh reading and clear the letter stability counter.
static void resumeAfterPause()
{
    flexSensors.reseedFilters();
    classifier.reset();
}

static void runCalibrationSteps();

static void runCalibration()
{
    runCalibrationSteps();
    resumeAfterPause();
}

static void runCalibrationSteps()
{
    printf("# --- Calibration ---\n");

    // Remember the current calibration so a bad attempt can be undone.
    FlexCalibration previous[NUM_FINGERS];
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        previous[f] = flexSensors.getCalibration(f);

    printf("# Fully EXTEND all five fingers and hold...\n");
    countdown(CALIBRATION_COUNTDOWN_S);
    printf("#   capturing - keep holding\n");
    bool ok = flexSensors.captureStraight(CALIBRATION_SAMPLES);

    if (ok) {
        printf("# Now fully BEND all five fingers and hold...\n");
        countdown(CALIBRATION_COUNTDOWN_S);
        printf("#   capturing - keep holding\n");
        ok = flexSensors.captureBent(CALIBRATION_SAMPLES);
    }

    if (!ok) {
        printf("# ERROR: ADC read failed during calibration. Previous calibration kept.\n");
        restoreCalibration(previous);
        signalCalibrationError();
        return;
    }

    // Every finger must have moved at least MIN_CALIBRATION_SPAN counts.
    bool allValid = true;
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        if (!flexSensors.isCalibrated(f))
            allValid = false;

    flexSensors.printCalibration();

    if (!allValid) {
        printf("# ERROR: a finger barely moved (see INVALID above). Previous calibration kept.\n");
        restoreCalibration(previous);
        signalCalibrationError();
        return;
    }

    printf("# Done - you can relax your hand.\n");
    signalCalibrationDone();
}

// Waits up to `timeout_ms` for a printable key, skipping Enter/space (some
// serial monitors send a line ending after each key). Returns -1 on timeout.
static int waitForKey(uint32_t timeout_ms)
{
    absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    while (!time_reached(deadline)) {
        int key = getchar_timeout_us(10000);
        if (key != PICO_ERROR_TIMEOUT && key > ' ' && key < 127)
            return key;
    }
    return -1;
}

// Records one letter template: averages the normalised finger values while
// the pose is held, uses it right away, and prints a line to paste into main.cpp.
static void recordTemplate()
{
    printf("# --- Record letter template ---\n");
    printf("# Type the letter to record (10 s)...\n");
    int key = waitForKey(10000);
    if (key < 0) {
        printf("# Timed out - nothing recorded.\n");
        return;
    }
    char letter = (key >= 'a' && key <= 'z') ? (char)(key - 'a' + 'A') : (char)key;
    if (letter < 'A' || letter > 'Z') {
        printf("# '%c' is not a letter - nothing recorded.\n", key);
        return;
    }

    printf("# Form the letter %c and hold...\n", letter);
    countdown(CALIBRATION_COUNTDOWN_S);
    printf("#   capturing - keep holding\n");

    uint8_t values[NUM_FINGERS];
    if (!flexSensors.captureNormalized(values, CALIBRATION_SAMPLES)) {
        printf("# ERROR: ADC read failed - nothing recorded.\n");
        signalCalibrationError();
        return;
    }
    if (!classifier.setTemplate(letter, values)) {
        printf("# ERROR: template table full - nothing recorded.\n");
        signalCalibrationError();
        return;
    }

    printf("# Recorded %c (active now, lost on reset). Paste into GESTURE_TEMPLATES:\n", letter);
    printf("#     { '%c', { %3u, %3u, %3u, %3u, %3u } },\n",
           letter, values[0], values[1], values[2], values[3], values[4]);
    signalCalibrationDone();
}

static void printCsvHeader()
{
    printf("time_ms,"
           "raw_thumb,raw_index,raw_middle,raw_ring,raw_pinky,"
           "norm_thumb,norm_index,norm_middle,norm_ring,norm_pinky,"
           "filt_thumb,filt_index,filt_middle,filt_ring,filt_pinky,"
           "best_letter,best_dist,accepted_letter,stable_letter\n");
}

// Letter for text output: '-' when there is none.
static char letterOrDash(char c) { return (c == GestureClassifier::NO_GESTURE) ? '-' : c; }

static void printReadings()
{
    if (csvOutput) {
        printf("%lu", (unsigned long)to_ms_since_boot(get_absolute_time()));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flexSensors.getRaw(f));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flexSensors.getNormalized(f));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flexSensors.getFiltered(f));
        const GestureClassifier::Match &m = classifier.lastMatch();
        printf(",%u,%lu,%u,%u\n", (unsigned)m.best, (unsigned long)m.bestDistance,
               (unsigned)m.accepted, (unsigned)classifier.stableLetter());
    } else {
        static const char *const LABEL[NUM_FINGERS] = { "Thumb", "Index", "Middle", "Ring", "Pinky" };
        for (uint8_t f = 0; f < NUM_FINGERS; f++) {
            printf("%s %3u/%3u/%3u  ", LABEL[f],
                   flexSensors.getRaw(f), flexSensors.getNormalized(f), flexSensors.getFiltered(f));
        }
        // Closest letter (distance), runner-up (distance) -> accepted / stable
        const GestureClassifier::Match &m = classifier.lastMatch();
        printf("| %c %6lu  %c %6lu -> %c [%c]\n",
               letterOrDash(m.best), (unsigned long)m.bestDistance,
               letterOrDash(m.runnerUp),
               (unsigned long)(m.runnerUpDistance == UINT32_MAX ? 0 : m.runnerUpDistance),
               letterOrDash(m.accepted), letterOrDash(classifier.stableLetter()));
    }
}

static void handleKey(int key)
{
    switch (key) {
    case 'c':
        runCalibration();
        break;
    case 'o':
        csvOutput = !csvOutput;
        printf("# Output format: %s\n", csvOutput ? "CSV" : "text");
        if (csvOutput)
            printCsvHeader();
        break;
    case 'p':
        flexSensors.printCalibration();
        break;
    case 'r':
        recordTemplate();
        resumeAfterPause();
        break;
    case 't':
        classifier.printTemplates();
        break;
    case 's':
        streamOutput = !streamOutput;
        printf("# Reading stream %s\n", streamOutput ? "on" : "paused");
        break;
    default:
        break;
    }
}

int main()
{
    stdio_init_all();

    // The Pico 2 W LED is wired to the CYW43 wireless chip, so it must be started first.
    if (cyw43_arch_init()) {
        printf("# CYW43 init failed\n");
        return -1;
    }
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);   // LED on = running
    cyw43_arch_gpio_put(CYW43_WL_GPIO_SMPS_PIN, 1);  // low-ripple mode for the 3.3 V regulator

    sleep_ms(2000);   // let the USB serial port connect (startup only)

    initI2CBus();
    initCalibrationButton();

    // Load the hard-coded calibration.
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        if (!flexSensors.setCalibration(f, FLEX_CALIBRATION[f].straight, FLEX_CALIBRATION[f].bent))
            printf("# WARNING: invalid hard-coded calibration for finger %u\n", f);
    }

    while (!flexSensors.init()) {
        printf("# ADS7830 not responding at 0x%02X - check wiring/power. Retrying...\n",
               ADS7830::DEFAULT_ADDRESS);
        sleep_ms(1000);
    }
    classifier.setThresholds(GESTURE_MAX_DISTANCE, GESTURE_MARGIN_PERCENT, GESTURE_STABLE_SAMPLES);

    printf("# ADS7830 ready. Calibrate: button on GP15 (pin 20) or key 'c'.\n");
    printf("# Keys: o = text/CSV, p = calibration, r = record letter, t = templates, s = pause stream\n");
    printf("# Text columns: finger raw/norm/filt | best dist  runner-up dist -> accepted [stable]\n");

    absolute_time_t nextSample = make_timeout_time_us(SAMPLE_PERIOD_US);
    absolute_time_t nextPrint  = make_timeout_time_us(PRINT_PERIOD_US);
    absolute_time_t nextLed    = make_timeout_time_us(LED_PERIOD_US);

    uint32_t failedUpdates = 0;     // failures since the last print
    bool     haveNewData   = false; // at least one good update since the last print
    bool     ledOn         = true;

    while (true) {
        // 100 Hz: read all five sensors.
        if (periodElapsed(nextSample, SAMPLE_PERIOD_US)) {
            if (flexSensors.update()) {
                haveNewData = true;

                // Distance -> closest -> threshold -> stable (see GestureClassifier.h).
                uint8_t fingers[NUM_FINGERS];
                flexSensors.getFilteredAll(fingers);
                if (classifier.update(fingers) &&
                    classifier.stableLetter() != GestureClassifier::NO_GESTURE) {
                    // A new letter is being held. (OLED update goes here later.)
                    printf("# LETTER: %c\n", classifier.stableLetter());
                }
            } else {
                failedUpdates++;
            }

            // The button is checked on the same 10 ms tick, which also debounces it.
            if (calibrationButtonPressed())
                runCalibration();
        }

        // 10 Hz: report.
        if (periodElapsed(nextPrint, PRINT_PERIOD_US)) {
            if (failedUpdates > 0) {
                printf("# ADC read failed %lu time(s) since last print (total I2C failures: %lu)\n",
                       (unsigned long)failedUpdates, (unsigned long)adc.failureCount());
                failedUpdates = 0;
            }
            if (haveNewData && streamOutput) {
                printReadings();
                haveNewData = false;
            }
        }

        // Heartbeat LED.
        if (periodElapsed(nextLed, LED_PERIOD_US)) {
            ledOn = !ledOn;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, ledOn);
        }

        // Serial commands (non-blocking: returns immediately if no key is waiting).
        int key = getchar_timeout_us(0);
        if (key != PICO_ERROR_TIMEOUT)
            handleKey(key);
    }
}
