// AppStateMachine.cpp - Top-level glove behaviour (diagram in AppStateMachine.h)
#include "AppStateMachine.h"

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"

static constexpr uint16_t TICKS_PER_SECOND     = 1000000 / TICK_PERIOD_US;
static constexpr uint16_t MAX_CAPTURE_FAILURES = 20;   // ADC failures before a capture gives up

// LED patterns (on ms, off ms)
static constexpr uint32_t LED_ASL_ON = 500,   LED_ASL_OFF = 500;    // slow even blink
static constexpr uint32_t LED_MOUSE_ON = 100, LED_MOUSE_OFF = 900;  // short blip
static constexpr uint32_t LED_COUNT_ON = 100, LED_COUNT_OFF = 100;  // fast blink: get into position
static constexpr uint32_t LED_WAIT_ON = 250,  LED_WAIT_OFF = 250;   // waiting for a key

static const char *const DIR_NAMES[] = {   // imu_dir_t order (imu.h)
    "between", "up", "down", "away", "toward", "left", "right",
};

static const char *dirName(imu_dir_t d)
{
    return ((unsigned)d < sizeof(DIR_NAMES) / sizeof(DIR_NAMES[0])) ? DIR_NAMES[d] : "?";
}

static char letterOrDash(char c) { return (c == GestureClassifier::NO_GESTURE) ? '-' : c; }

// Gravity component in m/s^2 -> 0..255 (0 = -1 g, 128 = 0, 255 = +1 g).
static uint8_t gravityToFeature(float ms2)
{
    float g = ms2 / 9.81f;
    if (g < -1.0f) g = -1.0f;
    if (g >  1.0f) g =  1.0f;
    return (uint8_t)((g + 1.0f) * 127.5f + 0.5f);
}

// -----------------------------------------------------------------------------

AppStateMachine::AppStateMachine(ADS7830 &adc, FlexSensors &flex, GestureClassifier &classifier,
                                 StatusLed &led, GloveDisplay &display, imu_data_t &imu)
    : adc_(adc), flex_(flex), classifier_(classifier), led_(led), display_(display), imu_(imu),
      imuPresent_(false),
      state_(State::ASL_KEYBOARD), returnState_(State::ASL_KEYBOARD), pendingEvent_(Event::NONE),
      phase_(Phase::WAIT_LETTER), phaseTicks_(0), captured_(0), captureFailures_(0),
      sum_{}, straight_{}, bent_{}, recordLetter_(0),
      csvOutput_(false), streamOutput_(true), printTicks_(0), failedUpdates_(0),
      typed_{}, typedLen_(0), bannerBig_{}, bannerSub_{}, bannerUntil_(nil_time)
{
}

void AppStateMachine::begin(bool imuPresent)
{
    imuPresent_ = imuPresent;

    classifier_.setThresholds(GESTURE_MAX_DISTANCE, GESTURE_MARGIN_PERCENT, GESTURE_STABLE_TICKS);
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        classifier_.setWeight(f, GESTURE_FINGER_WEIGHT);
    // Without an IMU the gravity features are constant, so never count them.
    uint8_t gravityWeight = imuPresent_ ? GESTURE_GRAVITY_WEIGHT : 0;
    classifier_.setWeight(FEAT_GRAV_X, gravityWeight);
    classifier_.setWeight(FEAT_GRAV_Y, gravityWeight);
    classifier_.setWeight(FEAT_GRAV_Z, gravityWeight);

    printHelp();
    enterState(State::ASL_KEYBOARD);
}

// -----------------------------------------------------------------------------
// State changes
// -----------------------------------------------------------------------------

void AppStateMachine::enterState(State next)
{
    // Remember which mode to come back to after calibration / recording.
    if ((next == State::CALIBRATING || next == State::RECORDING) &&
        (state_ == State::ASL_KEYBOARD || state_ == State::MOUSE))
        returnState_ = state_;

    state_      = next;
    phaseTicks_ = 0;

    switch (next) {
    case State::ASL_KEYBOARD:
        classifier_.reset();
        led_.setPattern(LED_ASL_ON, LED_ASL_OFF);
        printf("# MODE: ASL KEYBOARD%s\n", imuPresent_ ? "" : "  (no IMU: flex sensors only)");
        if (csvOutput_)
            printCsvHeader();
        break;

    case State::MOUSE:
        led_.setPattern(LED_MOUSE_ON, LED_MOUSE_OFF);
        printf("# MODE: MOUSE (placeholder - shows IMU + flex values only)\n");
        break;

    case State::CALIBRATING:
        phase_ = Phase::COUNTDOWN_STRAIGHT;
        led_.setPattern(LED_COUNT_ON, LED_COUNT_OFF);
        printf("# --- Calibration (CAL button or 'c' again = cancel) ---\n");
        printf("# Fully EXTEND all five fingers and hold...\n");
        break;

    case State::RECORDING:
        phase_ = Phase::WAIT_LETTER;
        led_.setPattern(LED_WAIT_ON, LED_WAIT_OFF);
        printf("# --- Record letter template ---\n");
        printf("# Type the letter to record (10 s; CAL button = cancel)...\n");
        break;
    }
}

void AppStateMachine::abortToPrevious(const char *message, const char *banner)
{
    printf("# %s\n", message);
    enterState(returnState_);
    led_.flash(25, 25, 1000);               // 1 s rapid flicker = error / cancelled
    showBanner(banner, "previous values kept");
}

void AppStateMachine::showBanner(const char *big, const char *sub)
{
    snprintf(bannerBig_, sizeof(bannerBig_), "%s", big);
    snprintf(bannerSub_, sizeof(bannerSub_), "%s", sub);
    bannerUntil_ = make_timeout_time_ms(DISPLAY_BANNER_MS);
}

// -----------------------------------------------------------------------------
// Tick: called every 10 ms
// -----------------------------------------------------------------------------

void AppStateMachine::tick(Event ev)
{
    // A key pressed since the last tick counts like a button.
    if (ev == Event::NONE)
        ev = pendingEvent_;
    pendingEvent_ = Event::NONE;

    // Read all five flex sensors (raw -> normalised -> filtered) every tick,
    // whatever the state, so the filters are always up to date.
    bool haveSample = flex_.update();
    if (!haveSample)
        failedUpdates_++;

    switch (state_) {
    case State::ASL_KEYBOARD: tickAsl(ev, haveSample);         break;
    case State::MOUSE:        tickMouse(ev);                   break;
    case State::CALIBRATING:  tickCalibration(ev, haveSample); break;
    case State::RECORDING:    tickRecording(ev, haveSample);   break;
    }

    // 10 Hz reading stream (only in the two modes, not during calibration).
    if (++printTicks_ >= PRINT_EVERY_TICKS) {
        printTicks_ = 0;
        if (failedUpdates_ > 0) {
            printf("# ADC read failed %lu time(s) (total I2C failures: %lu)\n",
                   (unsigned long)failedUpdates_, (unsigned long)adc_.failureCount());
            failedUpdates_ = 0;
        }
        if (streamOutput_) {
            if (state_ == State::ASL_KEYBOARD) printAslLine();
            else if (state_ == State::MOUSE)   printMouseLine();
        }
    }

    updateDisplay();
}

// ---- ASL keyboard -----------------------------------------------------------
// Read -> Normalize -> Filter (in tick) -> distance -> closest -> threshold
// -> stable (+ IMU still) -> type the letter.
void AppStateMachine::tickAsl(Event ev, bool haveSample)
{
    if (ev == Event::MODE_BUTTON) { enterState(State::MOUSE);       return; }
    if (ev == Event::CAL_BUTTON)  { enterState(State::CALIBRATING); return; }
    if (!haveSample)
        return;

    uint8_t features[NUM_FEATURES];
    buildFeatures(features);

    bool allowConfirm = !(imuPresent_ && GESTURE_REQUIRE_STILL) || imu_.still;
    if (classifier_.update(features, allowConfirm) &&
        classifier_.stableLetter() != GestureClassifier::NO_GESTURE)
        typeLetter(classifier_.stableLetter());
}

void AppStateMachine::typeLetter(char letter)
{
    if (typedLen_ >= TYPED_TEXT_MAX) {      // full: start a new line of text
        typedLen_ = 0;
    }
    typed_[typedLen_++] = letter;
    typed_[typedLen_]   = '\0';
    printf("# KEY: %c    text: %s\n", letter, typed_);
}

// ---- Mouse (placeholder) ----------------------------------------------------
void AppStateMachine::tickMouse(Event ev)
{
    if (ev == Event::MODE_BUTTON) { enterState(State::ASL_KEYBOARD); return; }
    if (ev == Event::CAL_BUTTON)  { enterState(State::CALIBRATING);  return; }
    // Cursor movement from the gyro goes here later.
}

// ---- Shared countdown / capture --------------------------------------------

bool AppStateMachine::countdown()
{
    if (phaseTicks_ % TICKS_PER_SECOND == 0)
        printf("#   %u...\n", (unsigned)((COUNTDOWN_TICKS - phaseTicks_ + TICKS_PER_SECOND - 1) / TICKS_PER_SECOND));
    return ++phaseTicks_ >= COUNTDOWN_TICKS;
}

void AppStateMachine::startCapture(Phase capturePhase)
{
    phase_           = capturePhase;
    phaseTicks_      = 0;
    captured_        = 0;
    captureFailures_ = 0;
    for (uint8_t f = 0; f < NUM_FEATURES; f++)
        sum_[f] = 0;
    led_.setPattern(1, 0);                  // solid on while capturing
    printf("#   capturing - keep holding\n");
}

// ---- Calibration -------------------------------------------------------------
void AppStateMachine::tickCalibration(Event ev, bool haveSample)
{
    if (ev == Event::CAL_BUTTON) {
        abortToPrevious("Calibration cancelled - previous calibration kept.", "CANCELLED");
        return;
    }
    // MODE button is ignored while calibrating.

    switch (phase_) {
    case Phase::COUNTDOWN_STRAIGHT:
        if (countdown())
            startCapture(Phase::CAPTURE_STRAIGHT);
        break;

    case Phase::COUNTDOWN_BENT:
        if (countdown())
            startCapture(Phase::CAPTURE_BENT);
        break;

    case Phase::CAPTURE_STRAIGHT:
    case Phase::CAPTURE_BENT:
        if (!haveSample) {
            if (++captureFailures_ > MAX_CAPTURE_FAILURES)
                abortToPrevious("ERROR: ADC read failed during calibration. Previous calibration kept.", "ADC ERROR");
            return;
        }
        for (uint8_t f = 0; f < NUM_FINGERS; f++)
            sum_[f] += flex_.getRaw(f);     // calibration uses RAW readings
        if (++captured_ < CAPTURE_TICKS)
            return;

        if (phase_ == Phase::CAPTURE_STRAIGHT) {
            for (uint8_t f = 0; f < NUM_FINGERS; f++)
                straight_[f] = (uint8_t)((sum_[f] + captured_ / 2) / captured_);
            phase_      = Phase::COUNTDOWN_BENT;
            phaseTicks_ = 0;
            led_.setPattern(LED_COUNT_ON, LED_COUNT_OFF);
            printf("# Now fully BEND all five fingers and hold...\n");
        } else {
            for (uint8_t f = 0; f < NUM_FINGERS; f++)
                bent_[f] = (uint8_t)((sum_[f] + captured_ / 2) / captured_);
            finishCalibration();
        }
        break;

    default:
        break;
    }
}

void AppStateMachine::finishCalibration()
{
    // Every finger must have moved at least MIN_CALIBRATION_SPAN counts.
    // Apply all five or none, so a bad attempt never leaves a mix.
    bool allValid = true;
    printf("# Measured (straight, bent):\n");
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        bool ok = FlexSensors::isValidSpan(straight_[f], bent_[f]);
        allValid = allValid && ok;
        printf("#   %-6s straight=%3u  bent=%3u  %s\n", FlexSensors::fingerName(f),
               straight_[f], bent_[f], ok ? "" : "<-- barely moved");
    }

    if (!allValid) {
        abortToPrevious("ERROR: a finger barely moved. Previous calibration kept.", "CAL FAILED");
        return;
    }

    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        flex_.setCalibration(f, straight_[f], bent_[f]);
    flex_.reseedFilters();                  // filtered values jump straight to the new scale
    flex_.printCalibration();
    printf("# Calibration done - you can relax your hand.\n");

    enterState(returnState_);
    led_.flash(1, 0, 1000);                 // solid 1 s = done
    showBanner("CAL DONE", "relax your hand");
}

// ---- Template recording -------------------------------------------------------
void AppStateMachine::tickRecording(Event ev, bool haveSample)
{
    if (ev == Event::CAL_BUTTON) {
        abortToPrevious("Recording cancelled - nothing recorded.", "CANCELLED");
        return;
    }

    switch (phase_) {
    case Phase::WAIT_LETTER:                // the letter arrives through handleKey()
        if (++phaseTicks_ >= RECORD_WAIT_TICKS)
            abortToPrevious("Timed out - nothing recorded.", "TIMED OUT");
        break;

    case Phase::COUNTDOWN_POSE:
        if (countdown())
            startCapture(Phase::CAPTURE_POSE);
        break;

    case Phase::CAPTURE_POSE: {
        if (!haveSample) {
            if (++captureFailures_ > MAX_CAPTURE_FAILURES)
                abortToPrevious("ERROR: ADC read failed - nothing recorded.", "ADC ERROR");
            return;
        }
        // Record exactly what the classifier sees: filtered fingers + gravity.
        uint8_t features[NUM_FEATURES];
        buildFeatures(features);
        for (uint8_t f = 0; f < NUM_FEATURES; f++)
            sum_[f] += features[f];
        if (++captured_ >= CAPTURE_TICKS)
            finishRecording();
        break;
    }

    default:
        break;
    }
}

void AppStateMachine::finishRecording()
{
    uint8_t v[NUM_FEATURES];
    for (uint8_t f = 0; f < NUM_FEATURES; f++)
        v[f] = (uint8_t)((sum_[f] + captured_ / 2) / captured_);

    if (!classifier_.setTemplate(recordLetter_, v)) {
        abortToPrevious("ERROR: template table full - nothing recorded.", "TABLE FULL");
        return;
    }

    printf("# Recorded %c (active now, lost on reset). Paste into GESTURE_TEMPLATES in config.h:\n",
           recordLetter_);
    printf("#     { '%c', { %3u, %3u, %3u, %3u, %3u,  %3u, %3u, %3u } },\n",
           recordLetter_, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    if (!imuPresent_)
        printf("#   (no IMU: gravity values are placeholders)\n");

    enterState(returnState_);
    led_.flash(1, 0, 1000);
    char big[11];
    snprintf(big, sizeof(big), "SAVED %c", recordLetter_);
    showBanner(big, "until reset - paste");
}

// -----------------------------------------------------------------------------
// Serial keys
// -----------------------------------------------------------------------------

void AppStateMachine::handleKey(int key)
{
    // While recording waits for its letter, the next printable key is the letter.
    if (state_ == State::RECORDING && phase_ == Phase::WAIT_LETTER) {
        if (key <= ' ' || key >= 127)       // ignore Enter / spaces from the serial monitor
            return;
        char letter = (key >= 'a' && key <= 'z') ? (char)(key - 'a' + 'A') : (char)key;
        if (letter < 'A' || letter > 'Z') {
            abortToPrevious("Not a letter - nothing recorded.", "NOT LETTER");
            return;
        }
        recordLetter_ = letter;
        phase_        = Phase::COUNTDOWN_POSE;
        phaseTicks_   = 0;
        led_.setPattern(LED_COUNT_ON, LED_COUNT_OFF);
        printf("# Form the letter %c and hold...\n", letter);
        return;
    }

    switch (key) {
    case 'c': pendingEvent_ = Event::CAL_BUTTON;  break;   // same as the CAL button
    case 'm': pendingEvent_ = Event::MODE_BUTTON; break;   // same as the MODE button

    case 'r':
        if (state_ == State::ASL_KEYBOARD)
            enterState(State::RECORDING);
        else
            printf("# 'r' only works in ASL keyboard mode\n");
        break;

    case 'o':
        csvOutput_ = !csvOutput_;
        printf("# Output format: %s\n", csvOutput_ ? "CSV" : "text");
        if (csvOutput_)
            printCsvHeader();
        break;

    case 's':
        streamOutput_ = !streamOutput_;
        printf("# Reading stream %s\n", streamOutput_ ? "on" : "paused (KEY lines still print)");
        break;

    case 'p': flex_.printCalibration();      break;
    case 't': classifier_.printTemplates();  break;

    case 'x':
        typedLen_  = 0;
        typed_[0]  = '\0';
        printf("# Typed text cleared\n");
        break;

    case 'z':
        if (imuPresent_)
            printf("# IMU heading %s\n", imu_zero_heading(&imu_) ? "zeroed" : "NOT zeroed (fingers vertical)");
        break;

    case 'h':
    case '?':
        printHelp();
        break;

    default:
        break;
    }
}

// -----------------------------------------------------------------------------
// Output
// -----------------------------------------------------------------------------

void AppStateMachine::buildFeatures(uint8_t out[NUM_FEATURES]) const
{
    flex_.getFilteredAll(out);              // features 0-4
    if (imuPresent_) {
        out[FEAT_GRAV_X] = gravityToFeature(imu_.gravity.x);
        out[FEAT_GRAV_Y] = gravityToFeature(imu_.gravity.y);
        out[FEAT_GRAV_Z] = gravityToFeature(imu_.gravity.z);
    } else {
        out[FEAT_GRAV_X] = out[FEAT_GRAV_Y] = out[FEAT_GRAV_Z] = 128;   // "0 g"
    }
}

void AppStateMachine::printHelp() const
{
    printf("# ---------------------------------------------------------------\n");
    printf("# Buttons: MODE (GP%u) = ASL <-> mouse, CAL (GP%u) = calibrate/cancel\n",
           MODE_BUTTON_PIN, CAL_BUTTON_PIN);
    printf("# Keys: m = mode, c = calibrate, r = record letter (ASL), t = templates,\n");
    printf("#       p = calibration, x = clear text, o = text/CSV, s = pause stream,\n");
    printf("#       z = zero IMU heading, h = this help\n");
    printf("# ASL line: finger raw/norm/filt | best dist  runner-up dist -> accepted [stable] | IMU\n");
    printf("# ---------------------------------------------------------------\n");
}

void AppStateMachine::printCsvHeader() const
{
    printf("time_ms,"
           "raw_thumb,raw_index,raw_middle,raw_ring,raw_pinky,"
           "norm_thumb,norm_index,norm_middle,norm_ring,norm_pinky,"
           "filt_thumb,filt_index,filt_middle,filt_ring,filt_pinky,"
           "grav_x,grav_y,grav_z,still,"
           "best_letter,best_dist,accepted_letter,stable_letter\n");
}

void AppStateMachine::printAslLine() const
{
    const GestureClassifier::Match &m = classifier_.lastMatch();
    uint8_t features[NUM_FEATURES];
    buildFeatures(features);

    if (csvOutput_) {
        // Letters as ASCII codes (76 = 'L', 0 = none) so every column is numeric.
        printf("%lu", (unsigned long)to_ms_since_boot(get_absolute_time()));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flex_.getRaw(f));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flex_.getNormalized(f));
        for (uint8_t f = 0; f < NUM_FINGERS; f++) printf(",%u", flex_.getFiltered(f));
        printf(",%u,%u,%u,%u", features[FEAT_GRAV_X], features[FEAT_GRAV_Y], features[FEAT_GRAV_Z],
               (unsigned)(imuPresent_ ? imu_.still : 1));
        printf(",%u,%lu,%u,%u\n", (unsigned)m.best, (unsigned long)m.bestDistance,
               (unsigned)m.accepted, (unsigned)classifier_.stableLetter());
        return;
    }

    static const char *const LABEL[NUM_FINGERS] = { "T", "I", "M", "R", "P" };
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        printf("%s %3u/%3u/%3u ", LABEL[f],
               flex_.getRaw(f), flex_.getNormalized(f), flex_.getFiltered(f));

    printf("| %c %6lu  %c %6lu -> %c [%c]",
           letterOrDash(m.best), (unsigned long)m.bestDistance,
           letterOrDash(m.runnerUp),
           (unsigned long)(m.runnerUpDistance == UINT32_MAX ? 0 : m.runnerUpDistance),
           letterOrDash(m.accepted), letterOrDash(classifier_.stableLetter()));

    if (imuPresent_)
        printf(" | g %3u %3u %3u %s\n", features[FEAT_GRAV_X], features[FEAT_GRAV_Y],
               features[FEAT_GRAV_Z], imu_.still ? "still" : "MOVING");
    else
        printf("\n");
}

void AppStateMachine::printMouseLine() const
{
    if (!imuPresent_) {
        printf("MOUSE  (no IMU)  flex filt %3u %3u %3u %3u %3u\n",
               flex_.getFiltered(THUMB), flex_.getFiltered(INDEX), flex_.getFiltered(MIDDLE),
               flex_.getFiltered(RING), flex_.getFiltered(PINKY));
        return;
    }
    const float RAD2DEG = 57.29578f;
    printf("MOUSE  gyro %6.1f %6.1f %6.1f deg/s  palm %-7s fingers %-7s %s  flex filt %3u %3u %3u %3u %3u\n",
           imu_.gyro.x * RAD2DEG, imu_.gyro.y * RAD2DEG, imu_.gyro.z * RAD2DEG,
           dirName(imu_.pose.palm), dirName(imu_.pose.fingers), imu_.still ? "still " : "MOVING",
           flex_.getFiltered(THUMB), flex_.getFiltered(INDEX), flex_.getFiltered(MIDDLE),
           flex_.getFiltered(RING), flex_.getFiltered(PINKY));
}

// -----------------------------------------------------------------------------
// Display: describe what should be on screen; GloveDisplay draws it
// -----------------------------------------------------------------------------

uint8_t AppStateMachine::secondsLeft() const
{
    if (phaseTicks_ >= COUNTDOWN_TICKS)
        return 0;
    return (uint8_t)((COUNTDOWN_TICKS - phaseTicks_ + TICKS_PER_SECOND - 1) / TICKS_PER_SECOND);
}

void AppStateMachine::updateDisplay()
{
    DisplayModel m;
    memset(&m, 0, sizeof(m));   // every byte set, so models compare cleanly

    const char *imuStatus = !imuPresent_ ? "NO IMU" : (imu_.still ? "IMU" : "MOVE");

    // A result banner ("CAL DONE", "SAVED L", ...) covers the screen briefly.
    if (!is_nil_time(bannerUntil_) && !time_reached(bannerUntil_)) {
        m.screen = DisplayModel::BANNER;
        snprintf(m.big, sizeof(m.big), "%s", bannerBig_);
        snprintf(m.sub, sizeof(m.sub), "%s", bannerSub_);
        display_.update(m);
        return;
    }

    switch (state_) {
    case State::ASL_KEYBOARD: {
        m.screen = DisplayModel::ASL;
        snprintf(m.title, sizeof(m.title), "ASL KEYBOARD");
        snprintf(m.status, sizeof(m.status), "%s", imuStatus);

        const GestureClassifier::Match &match = classifier_.lastMatch();
        m.letter = match.accepted;
        if (match.accepted == GestureClassifier::NO_GESTURE)
            m.letterState = 0;
        else
            m.letterState = (classifier_.stableLetter() == match.accepted) ? 2 : 1;

        // Match bar, in 10% steps so small jitter does not redraw the screen.
        uint32_t pct = 0;
        if (match.best != GestureClassifier::NO_GESTURE && match.bestDistance < GESTURE_MAX_DISTANCE)
            pct = 100 - (uint32_t)((uint64_t)match.bestDistance * 100 / GESTURE_MAX_DISTANCE);
        m.matchPercent = (uint8_t)(pct / 10 * 10);

        // Last 20 typed characters + a cursor.
        const char *tail = typed_ + (typedLen_ > 20 ? typedLen_ - 20 : 0);
        snprintf(m.typed, sizeof(m.typed), "%.20s_", tail);
        break;
    }

    case State::MOUSE:
        m.screen = DisplayModel::MOUSE;
        snprintf(m.title, sizeof(m.title), "MOUSE");
        snprintf(m.status, sizeof(m.status), "%s", imuStatus);
        snprintf(m.big, sizeof(m.big), "MOUSE MODE");
        if (imuPresent_) {
            snprintf(m.sub,  sizeof(m.sub),  "palm:    %s", dirName(imu_.pose.palm));
            snprintf(m.sub2, sizeof(m.sub2), "fingers: %s", dirName(imu_.pose.fingers));
        } else {
            snprintf(m.sub, sizeof(m.sub), "no IMU connected");
        }
        break;

    case State::CALIBRATING:
        m.screen = DisplayModel::CALIBRATING;
        snprintf(m.title, sizeof(m.title), "CALIBRATE");
        snprintf(m.hint, sizeof(m.hint), "CAL btn = cancel");
        switch (phase_) {
        case Phase::COUNTDOWN_STRAIGHT:
            snprintf(m.status, sizeof(m.status), "1/2");
            snprintf(m.big, sizeof(m.big), "EXTEND");
            snprintf(m.sub, sizeof(m.sub), "all fingers straight");
            m.countdown = secondsLeft();
            break;
        case Phase::CAPTURE_STRAIGHT:
            snprintf(m.status, sizeof(m.status), "1/2");
            snprintf(m.big, sizeof(m.big), "HOLD");
            snprintf(m.sub, sizeof(m.sub), "capturing straight");
            break;
        case Phase::COUNTDOWN_BENT:
            snprintf(m.status, sizeof(m.status), "2/2");
            snprintf(m.big, sizeof(m.big), "MAKE FIST");
            snprintf(m.sub, sizeof(m.sub), "bend all fingers");
            m.countdown = secondsLeft();
            break;
        case Phase::CAPTURE_BENT:
            snprintf(m.status, sizeof(m.status), "2/2");
            snprintf(m.big, sizeof(m.big), "HOLD");
            snprintf(m.sub, sizeof(m.sub), "capturing fist");
            break;
        default:
            break;
        }
        break;

    case State::RECORDING:
        m.screen = DisplayModel::RECORDING;
        snprintf(m.title, sizeof(m.title), "RECORD LETTER");
        snprintf(m.hint, sizeof(m.hint), "CAL btn = cancel");
        switch (phase_) {
        case Phase::WAIT_LETTER:
            snprintf(m.big, sizeof(m.big), "TYPE KEY");
            snprintf(m.sub, sizeof(m.sub), "letter on keyboard");
            break;
        case Phase::COUNTDOWN_POSE:
            snprintf(m.big, sizeof(m.big), "FORM %c", recordLetter_);
            snprintf(m.sub, sizeof(m.sub), "get into position");
            m.countdown = secondsLeft();
            break;
        case Phase::CAPTURE_POSE:
            snprintf(m.big, sizeof(m.big), "HOLD %c", recordLetter_);
            snprintf(m.sub, sizeof(m.sub), "capturing");
            break;
        default:
            break;
        }
        break;
    }

    display_.update(m);
}
