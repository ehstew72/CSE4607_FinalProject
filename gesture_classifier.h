// gesture_classifier.h - Nearest-template ASL letter recognition
//
// Pipeline (one call to gesture_update() per sensor sample):
//   1. Weighted squared Euclidean distance from the current feature vector to
//      every template
//   2. Closest gesture = template with the smallest distance
//   3. Threshold: reject if the closest match is too far away (not a letter),
//      or if the runner-up letter is nearly as close (ambiguous)
//   4. Stable: the same result must win for `stable_samples` updates in a row
//      (and the caller's gate, e.g. "IMU says the hand is still", must allow
//      it) before it is reported
//
// Features are all on a 0-255 scale:
//   0-4  finger bend from flex_sensors (0 = extended, 255 = fully bent)
//   5-7  gravity direction in the hand frame from the IMU
//        (0 = -1 g, 128 = 0, 255 = +1 g along the sensor's x / y / z axis)
// Templates are stored on that scale, so they stay valid after recalibration.
#ifndef GESTURE_CLASSIFIER_H
#define GESTURE_CLASSIFIER_H

#include <stdbool.h>
#include <stdint.h>
#include "flex_sensors.h"   // finger_t / NUM_FINGERS

enum {
    FEAT_THUMB = THUMB, FEAT_INDEX = INDEX, FEAT_MIDDLE = MIDDLE, FEAT_RING = RING, FEAT_PINKY = PINKY,
    FEAT_GRAV_X = NUM_FINGERS,
    FEAT_GRAV_Y,
    FEAT_GRAV_Z,
    NUM_FEATURES
};

#define GESTURE_NONE          0    // no letter recognised
#define GESTURE_MAX_TEMPLATES 32
#define GESTURE_WEIGHT_ONE    4    // weights are in quarters: 4 = x1.0

// One reference pose. A letter may appear in several templates (variants).
typedef struct {
    char    letter;
    uint8_t features[NUM_FEATURES];   // THUMB INDEX MIDDLE RING PINKY GX GY GZ
} gesture_template_t;

// Result of classifying one sample (before the stability check).
typedef struct {
    char     best;                // closest letter (GESTURE_NONE if no templates)
    uint32_t best_distance;
    char     runner_up;           // closest DIFFERENT letter (GESTURE_NONE if none)
    uint32_t runner_up_distance;  // UINT32_MAX if there is no runner-up
    char     accepted;            // best if it passed the thresholds, else GESTURE_NONE
} gesture_match_t;

typedef struct {
    gesture_template_t templates[GESTURE_MAX_TEMPLATES];
    uint8_t            count;
    uint8_t            weight[NUM_FEATURES];

    uint32_t max_distance;
    uint16_t margin_percent;
    uint16_t stable_samples;

    gesture_match_t match;
    char     candidate;          // result currently being counted
    uint16_t candidate_count;    // how many updates in a row it has won
    char     stable;             // last reported stable result
} gesture_classifier_t;

// Copies the templates (up to GESTURE_MAX_TEMPLATES), so they can be changed
// at runtime. All weights start at GESTURE_WEIGHT_ONE.
void gesture_setup(gesture_classifier_t *gc, const gesture_template_t *templates, uint8_t count);

// Tuning:
//   max_distance:   reject if the closest (weighted) squared distance is above this
//   margin_percent: reject if runner_up_distance < best_distance * margin_percent / 100
//                   (e.g. 200 = runner-up must be at least twice as far away)
//   stable_samples: consecutive identical results needed before reporting
void gesture_set_thresholds(gesture_classifier_t *gc, uint32_t max_distance,
                            uint16_t margin_percent, uint16_t stable_samples);

// Per-feature weight in quarters (GESTURE_WEIGHT_ONE = 4 = x1.0, 2 = x0.5, 0 = ignore).
void    gesture_set_weight(gesture_classifier_t *gc, uint8_t feature, uint8_t weight);
uint8_t gesture_weight(const gesture_classifier_t *gc, uint8_t feature);

// Classifies one sample. Returns true when the stable result CHANGES
// (to a new letter or to GESTURE_NONE). Holding a letter reports it once.
// allow_confirm = false holds back confirming a NEW letter (e.g. while the
// hand is still moving); it does not block going back to GESTURE_NONE.
bool gesture_update(gesture_classifier_t *gc, const uint8_t features[NUM_FEATURES], bool allow_confirm);

// Clears the stability state (use after a pause or a mode change).
void gesture_reset(gesture_classifier_t *gc);

const gesture_match_t *gesture_last_match(const gesture_classifier_t *gc);
char                   gesture_stable_letter(const gesture_classifier_t *gc);

// Replaces the first template for `letter`, or adds one if there is none.
// Returns false if the table is full.
bool gesture_set_template(gesture_classifier_t *gc, char letter, const uint8_t features[NUM_FEATURES]);

// Prints the template table over USB serial, ready to paste into config.h.
void gesture_print_templates(const gesture_classifier_t *gc);

// Weighted squared distance between two feature vectors.
uint32_t gesture_distance(const gesture_classifier_t *gc,
                          const uint8_t a[NUM_FEATURES], const uint8_t b[NUM_FEATURES]);

#endif
