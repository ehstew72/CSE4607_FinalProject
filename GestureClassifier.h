// GestureClassifier.h - Nearest-template ASL letter recognition
//
// Pipeline (one call to update() per sensor sample):
//   1. Weighted squared Euclidean distance from the current feature vector to
//      every template
//   2. Closest gesture = template with the smallest distance
//   3. Threshold: reject if the closest match is too far away (not a letter),
//      or if the runner-up letter is nearly as close (ambiguous)
//   4. Stable: the same result must win for `stableSamples` updates in a row
//      (and the caller's gate, e.g. "IMU says the hand is still", must allow
//      it) before it is reported
//
// Features are all on a 0-255 scale:
//   0-4  finger bend from FlexSensors (0 = extended, 255 = fully bent)
//   5-7  gravity direction in the hand frame from the IMU
//        (0 = -1 g, 128 = 0, 255 = +1 g along the sensor's x / y / z axis)
// Templates are stored on that scale, so they stay valid after recalibration.
#pragma once

#include <stdint.h>
#include "FlexSensors.h"   // Finger / NUM_FINGERS

enum Feature : uint8_t {
    FEAT_THUMB = THUMB, FEAT_INDEX = INDEX, FEAT_MIDDLE = MIDDLE, FEAT_RING = RING, FEAT_PINKY = PINKY,
    FEAT_GRAV_X = NUM_FINGERS,
    FEAT_GRAV_Y,
    FEAT_GRAV_Z,
    NUM_FEATURES
};

// One reference pose. A letter may appear in several templates (variants).
struct GestureTemplate {
    char    letter;
    uint8_t features[NUM_FEATURES];   // THUMB INDEX MIDDLE RING PINKY GX GY GZ
};

class GestureClassifier {
public:
    static constexpr char    NO_GESTURE    = 0;    // no letter recognised
    static constexpr uint8_t MAX_TEMPLATES = 32;
    static constexpr uint8_t WEIGHT_ONE    = 4;    // weights are in quarters: 4 = x1.0

    // Result of classifying one sample (before the stability check).
    struct Match {
        char     best;              // closest letter (NO_GESTURE if no templates)
        uint32_t bestDistance;
        char     runnerUp;          // closest DIFFERENT letter (NO_GESTURE if none)
        uint32_t runnerUpDistance;  // UINT32_MAX if there is no runner-up
        char     accepted;          // best if it passed the thresholds, else NO_GESTURE
    };

    // Copies the templates (up to MAX_TEMPLATES), so they can be changed at runtime.
    // All weights start at WEIGHT_ONE.
    GestureClassifier(const GestureTemplate *templates, uint8_t count);

    // Tuning:
    //   maxDistance:   reject if the closest (weighted) squared distance is above this
    //   marginPercent: reject if runnerUpDistance < bestDistance * marginPercent / 100
    //                  (e.g. 200 = runner-up must be at least twice as far away)
    //   stableSamples: consecutive identical results needed before reporting
    void setThresholds(uint32_t maxDistance, uint16_t marginPercent, uint16_t stableSamples);

    // Per-feature weight in quarters (WEIGHT_ONE = 4 = x1.0, 2 = x0.5, 0 = ignore).
    void setWeight(uint8_t feature, uint8_t weight);
    uint8_t weight(uint8_t feature) const;

    // Classifies one sample. Returns true when the stable result CHANGES
    // (to a new letter or to NO_GESTURE). Holding a letter reports it once.
    // allowConfirm = false holds back confirming a NEW letter (e.g. while the
    // hand is still moving); it does not block going back to NO_GESTURE.
    bool update(const uint8_t features[NUM_FEATURES], bool allowConfirm = true);

    // Clears the stability state (use after a pause or a mode change).
    void reset();

    const Match &lastMatch() const { return match_; }
    char stableLetter() const { return stable_; }

    // Replaces the first template for `letter`, or adds one if there is none.
    // Returns false if the table is full.
    bool setTemplate(char letter, const uint8_t features[NUM_FEATURES]);

    // Prints the template table over USB serial, ready to paste into config.h.
    void printTemplates() const;

    // Weighted squared distance between two feature vectors.
    uint32_t distance(const uint8_t a[NUM_FEATURES], const uint8_t b[NUM_FEATURES]) const;

private:
    void classify(const uint8_t features[NUM_FEATURES]);

    GestureTemplate templates_[MAX_TEMPLATES];
    uint8_t         count_;
    uint8_t         weight_[NUM_FEATURES];

    uint32_t maxDistance_;
    uint16_t marginPercent_;
    uint16_t stableSamples_;

    Match    match_;
    char     candidate_;       // result currently being counted
    uint16_t candidateCount_;  // how many updates in a row it has won
    char     stable_;          // last reported stable result
};
