// gesture_classifier.c - Nearest-template ASL letter recognition
#include "gesture_classifier.h"

#include <stdio.h>

// Defaults; the app normally overrides these with gesture_set_thresholds().
#define DEFAULT_MAX_DISTANCE   20000
#define DEFAULT_MARGIN_PERCENT 200
#define DEFAULT_STABLE_SAMPLES 30

void gesture_setup(gesture_classifier_t *gc, const gesture_template_t *templates, uint8_t count)
{
    gc->count = 0;
    for (uint8_t i = 0; i < count && i < GESTURE_MAX_TEMPLATES; i++)
        gc->templates[gc->count++] = templates[i];
    for (uint8_t f = 0; f < NUM_FEATURES; f++)
        gc->weight[f] = GESTURE_WEIGHT_ONE;

    gc->max_distance   = DEFAULT_MAX_DISTANCE;
    gc->margin_percent = DEFAULT_MARGIN_PERCENT;
    gc->stable_samples = DEFAULT_STABLE_SAMPLES;
    gesture_reset(gc);
}

void gesture_set_thresholds(gesture_classifier_t *gc, uint32_t max_distance,
                            uint16_t margin_percent, uint16_t stable_samples)
{
    gc->max_distance   = max_distance;
    gc->margin_percent = margin_percent;
    gc->stable_samples = (stable_samples == 0) ? 1 : stable_samples;
}

void gesture_set_weight(gesture_classifier_t *gc, uint8_t feature, uint8_t weight)
{
    if (feature < NUM_FEATURES)
        gc->weight[feature] = weight;
}

uint8_t gesture_weight(const gesture_classifier_t *gc, uint8_t feature)
{
    return (feature < NUM_FEATURES) ? gc->weight[feature] : 0;
}

void gesture_reset(gesture_classifier_t *gc)
{
    gc->match.best               = GESTURE_NONE;
    gc->match.best_distance      = UINT32_MAX;
    gc->match.runner_up          = GESTURE_NONE;
    gc->match.runner_up_distance = UINT32_MAX;
    gc->match.accepted           = GESTURE_NONE;
    gc->candidate       = GESTURE_NONE;
    gc->candidate_count = 0;
    gc->stable          = GESTURE_NONE;
}

uint32_t gesture_distance(const gesture_classifier_t *gc,
                          const uint8_t a[NUM_FEATURES], const uint8_t b[NUM_FEATURES])
{
    // sum of weight x diff^2. Largest possible: 8 features x 255 (max weight)
    // x 255^2 = 132.7 million, which fits in 32 bits. Weights are in quarters,
    // so divide by 4 at the end (rounded) - with every weight at x1.0 this is
    // the plain squared Euclidean distance.
    uint32_t sum = 0;
    for (uint8_t f = 0; f < NUM_FEATURES; f++) {
        int32_t d = (int32_t)a[f] - (int32_t)b[f];
        sum += (uint32_t)gc->weight[f] * (uint32_t)(d * d);
    }
    return (sum + GESTURE_WEIGHT_ONE / 2) / GESTURE_WEIGHT_ONE;
}

static void classify(gesture_classifier_t *gc, const uint8_t features[NUM_FEATURES])
{
    gesture_match_t m = { GESTURE_NONE, UINT32_MAX, GESTURE_NONE, UINT32_MAX, GESTURE_NONE };

    // Closest template overall.
    for (uint8_t i = 0; i < gc->count; i++) {
        uint32_t d = gesture_distance(gc, features, gc->templates[i].features);
        if (d < m.best_distance) {
            m.best_distance = d;
            m.best          = gc->templates[i].letter;
        }
    }

    // Closest template of a DIFFERENT letter (variants of the best letter
    // must not count as competition).
    for (uint8_t i = 0; i < gc->count; i++) {
        if (gc->templates[i].letter == m.best)
            continue;
        uint32_t d = gesture_distance(gc, features, gc->templates[i].features);
        if (d < m.runner_up_distance) {
            m.runner_up_distance = d;
            m.runner_up          = gc->templates[i].letter;
        }
    }

    // Thresholds. 64-bit maths so best_distance x margin_percent cannot overflow.
    bool close_enough = (m.best != GESTURE_NONE) && (m.best_distance <= gc->max_distance);
    bool unambiguous  = (uint64_t)m.runner_up_distance * 100 >= (uint64_t)m.best_distance * gc->margin_percent;
    m.accepted = (close_enough && unambiguous) ? m.best : GESTURE_NONE;

    gc->match = m;
}

bool gesture_update(gesture_classifier_t *gc, const uint8_t features[NUM_FEATURES], bool allow_confirm)
{
    classify(gc, features);

    // Stability: count how many updates in a row gave the same result.
    if (gc->match.accepted == gc->candidate) {
        if (gc->candidate_count < gc->stable_samples)
            gc->candidate_count++;
    } else {
        gc->candidate       = gc->match.accepted;
        gc->candidate_count = 1;
    }

    // The gate only holds back NEW letters; dropping back to "no gesture"
    // is always allowed.
    bool gate_open = allow_confirm || gc->candidate == GESTURE_NONE;

    if (gc->candidate_count >= gc->stable_samples && gc->candidate != gc->stable && gate_open) {
        gc->stable = gc->candidate;
        return true;
    }
    return false;
}

const gesture_match_t *gesture_last_match(const gesture_classifier_t *gc)
{
    return &gc->match;
}

char gesture_stable_letter(const gesture_classifier_t *gc)
{
    return gc->stable;
}

bool gesture_set_template(gesture_classifier_t *gc, char letter, const uint8_t features[NUM_FEATURES])
{
    uint8_t index = gc->count;
    for (uint8_t i = 0; i < gc->count; i++) {
        if (gc->templates[i].letter == letter) {
            index = i;
            break;
        }
    }
    if (index >= GESTURE_MAX_TEMPLATES)
        return false;

    gc->templates[index].letter = letter;
    for (uint8_t f = 0; f < NUM_FEATURES; f++)
        gc->templates[index].features[f] = features[f];
    if (index == gc->count)
        gc->count++;
    return true;
}

void gesture_print_templates(const gesture_classifier_t *gc)
{
    printf("# Gesture templates (fingers: 0 = extended, 255 = bent; gravity: 128 = 0 g):\n");
    printf("#   static const gesture_template_t GESTURE_TEMPLATES[] = {\n");
    printf("#       //       THUMB INDEX MIDDLE RING PINKY  GX   GY   GZ\n");
    for (uint8_t i = 0; i < gc->count; i++) {
        const uint8_t *v = gc->templates[i].features;
        printf("#       { '%c', { %3u,  %3u,  %3u,   %3u, %3u,  %3u, %3u, %3u } },\n",
               gc->templates[i].letter, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    }
    printf("#   };\n");
}
