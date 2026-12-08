// GestureClassifier.h - Nearest-template ASL letter recognition from finger bend values
//
// Pipeline (one call to update() per sensor sample):
//   1. Squared Euclidean distance from the current finger values to every template
//   2. Closest gesture = template with the smallest distance
//   3. Threshold: reject if the closest match is too far away (not a letter),
//      or if the runner-up letter is nearly as close (ambiguous)
//   4. Stable: the same result must win for `stableSamples` updates in a row
//      before it is reported
//
// Finger values use the FlexSensors normalised scale: 0 = extended, 255 = fully bent.
// Templates are stored in that scale, so they stay valid after recalibration.
#pragma once

#include <stdint.h>
#include "FlexSensors.h"   // Finger / NUM_FINGERS

// One reference pose. A letter may appear in several templates (variants).
struct GestureTemplate {
    char    letter;
    uint8_t fingers[NUM_FINGERS];   // THUMB, INDEX, MIDDLE, RING, PINKY
};

class GestureClassifier {
public:
    static constexpr char    NO_GESTURE    = 0;    // no letter recognised
    static constexpr uint8_t MAX_TEMPLATES = 32;

    // Result of classifying one sample (before the stability check).
    struct Match {
        char     best;              // closest letter (NO_GESTURE if no templates)
        uint32_t bestDistance;
        char     runnerUp;          // closest DIFFERENT letter (NO_GESTURE if none)
        uint32_t runnerUpDistance;  // UINT32_MAX if there is no runner-up
        char     accepted;          // best if it passed the thresholds, else NO_GESTURE
    };

    // Copies the templates (up to MAX_TEMPLATES), so they can be changed at runtime.
    GestureClassifier(const GestureTemplate *templates, uint8_t count);

    // Tuning:
    //   maxDistance:   reject if the closest squared distance is above this
    //   marginPercent: reject if runnerUpDistance < bestDistance * marginPercent / 100
    //                  (e.g. 200 = runner-up must be at least twice as far away)
    //   stableSamples: consecutive identical results needed before reporting
    void setThresholds(uint32_t maxDistance, uint16_t marginPercent, uint16_t stableSamples);

    // Classifies one sample. Returns true when the stable result CHANGES
    // (to a new letter or to NO_GESTURE). Holding a letter reports it once.
    bool update(const uint8_t fingers[NUM_FINGERS]);

    // Clears the stability state (use after a pause such as calibration).
    void reset();

    const Match &lastMatch() const { return match_; }
    char stableLetter() const { return stable_; }

    // Replaces the first template for `letter`, or adds one if there is none.
    // Returns false if the table is full.
    bool setTemplate(char letter, const uint8_t fingers[NUM_FINGERS]);

    // Prints the template table over USB serial, ready to paste into main.cpp.
    void printTemplates() const;

    static uint32_t squaredDistance(const uint8_t a[NUM_FINGERS], const uint8_t b[NUM_FINGERS]);

private:
    void classify(const uint8_t fingers[NUM_FINGERS]);

    GestureTemplate templates_[MAX_TEMPLATES];
    uint8_t         count_;

    uint32_t maxDistance_;
    uint16_t marginPercent_;
    uint16_t stableSamples_;

    Match    match_;
    char     candidate_;       // result currently being counted
    uint16_t candidateCount_;  // how many updates in a row it has won
    char     stable_;          // last reported stable result
};
