// AppStateMachine.h - Top-level glove behaviour (see the state diagram below)
//
//            MODE btn / 'm'                 MODE btn / 'm'
//   ┌──────────────┐ ───────────► ┌──────────────┐
//   │ ASL_KEYBOARD │              │    MOUSE     │  (placeholder: prints IMU + flex)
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
// Nothing here ever sleeps: tick() is called every 10 ms and each state does
// one small step, so the IMU, LED and serial keep running during calibration.
#pragma once

#include <stdint.h>
#include "ADS7830.h"
#include "FlexSensors.h"
#include "GestureClassifier.h"
#include "StatusLed.h"
#include "GloveDisplay.h"
#include "imu.h"
#include "config.h"

class AppStateMachine {
public:
    enum class State : uint8_t { ASL_KEYBOARD, MOUSE, CALIBRATING, RECORDING };
    enum class Event : uint8_t { NONE, MODE_BUTTON, CAL_BUTTON };

    AppStateMachine(ADS7830 &adc, FlexSensors &flex, GestureClassifier &classifier,
                    StatusLed &led, GloveDisplay &display, imu_data_t &imu);

    // Call once after the sensors are initialised.
    void begin(bool imuPresent);

    // Call every TICK_PERIOD_US with any button event from this tick.
    void tick(Event ev);

    // Call with every character received over USB serial.
    void handleKey(int key);

    State state() const { return state_; }

private:
    // Sub-steps used by CALIBRATING and RECORDING.
    enum class Phase : uint8_t {
        WAIT_LETTER,          // RECORDING only: waiting for the letter key
        COUNTDOWN_STRAIGHT,   // CALIBRATING: get into the pose
        CAPTURE_STRAIGHT,     //              averaging
        COUNTDOWN_BENT,
        CAPTURE_BENT,
        COUNTDOWN_POSE,       // RECORDING: get into the letter's pose
        CAPTURE_POSE,
    };

    void enterState(State next);
    void tickAsl(Event ev, bool haveSample);
    void tickMouse(Event ev);
    void tickCalibration(Event ev, bool haveSample);
    void tickRecording(Event ev, bool haveSample);

    // Shared countdown/capture helpers. countdown() returns true when finished.
    bool countdown();
    void startCapture(Phase capturePhase);
    void finishCalibration();
    void finishRecording();
    void abortToPrevious(const char *message, const char *banner);
    void showBanner(const char *big, const char *sub);
    void updateDisplay();
    uint8_t secondsLeft() const;

    void buildFeatures(uint8_t out[NUM_FEATURES]) const;
    void typeLetter(char letter);

    void printHelp() const;
    void printCsvHeader() const;
    void printAslLine() const;
    void printMouseLine() const;

    ADS7830           &adc_;
    FlexSensors       &flex_;
    GestureClassifier &classifier_;
    StatusLed         &led_;
    GloveDisplay      &display_;
    imu_data_t        &imu_;
    bool               imuPresent_;

    State    state_;
    State    returnState_;     // where CALIBRATING / RECORDING go back to
    Event    pendingEvent_;    // from serial keys, used on the next tick

    // Countdown / capture
    Phase    phase_;
    uint16_t phaseTicks_;
    uint16_t captured_;
    uint16_t captureFailures_;
    uint32_t sum_[NUM_FEATURES];
    uint8_t  straight_[NUM_FINGERS];
    uint8_t  bent_[NUM_FINGERS];
    char     recordLetter_;

    // Output
    bool     csvOutput_;
    bool     streamOutput_;
    uint16_t printTicks_;
    uint32_t failedUpdates_;
    char     typed_[TYPED_TEXT_MAX + 1];
    uint16_t typedLen_;

    // Display banner ("CAL DONE", "SAVED L", ...) shown until bannerUntil_
    char            bannerBig_[11];
    char            bannerSub_[22];
    absolute_time_t bannerUntil_;
};
