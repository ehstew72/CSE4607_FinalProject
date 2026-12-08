// GestureClassifier.cpp - Nearest-template ASL letter recognition
#include "GestureClassifier.h"

#include <stdio.h>

// Defaults; the app normally overrides these with setThresholds().
static constexpr uint32_t DEFAULT_MAX_DISTANCE   = 20000;
static constexpr uint16_t DEFAULT_MARGIN_PERCENT = 200;
static constexpr uint16_t DEFAULT_STABLE_SAMPLES = 30;

GestureClassifier::GestureClassifier(const GestureTemplate *templates, uint8_t count)
    : count_(0),
      maxDistance_(DEFAULT_MAX_DISTANCE),
      marginPercent_(DEFAULT_MARGIN_PERCENT),
      stableSamples_(DEFAULT_STABLE_SAMPLES)
{
    for (uint8_t i = 0; i < count && i < MAX_TEMPLATES; i++)
        templates_[count_++] = templates[i];
    for (uint8_t f = 0; f < NUM_FEATURES; f++)
        weight_[f] = WEIGHT_ONE;
    reset();
}

void GestureClassifier::setThresholds(uint32_t maxDistance, uint16_t marginPercent, uint16_t stableSamples)
{
    maxDistance_   = maxDistance;
    marginPercent_ = marginPercent;
    stableSamples_ = (stableSamples == 0) ? 1 : stableSamples;
}

void GestureClassifier::setWeight(uint8_t feature, uint8_t weight)
{
    if (feature < NUM_FEATURES)
        weight_[feature] = weight;
}

uint8_t GestureClassifier::weight(uint8_t feature) const
{
    return (feature < NUM_FEATURES) ? weight_[feature] : 0;
}

void GestureClassifier::reset()
{
    match_          = { NO_GESTURE, UINT32_MAX, NO_GESTURE, UINT32_MAX, NO_GESTURE };
    candidate_      = NO_GESTURE;
    candidateCount_ = 0;
    stable_         = NO_GESTURE;
}

uint32_t GestureClassifier::distance(const uint8_t a[NUM_FEATURES], const uint8_t b[NUM_FEATURES]) const
{
    // sum of weight x diff^2. Largest possible: 8 features x 255 (max weight)
    // x 255^2 = 132.7 million, which fits in 32 bits. Weights are in quarters,
    // so divide by 4 at the end (rounded) - with every weight at x1.0 this is
    // the plain squared Euclidean distance.
    uint32_t sum = 0;
    for (uint8_t f = 0; f < NUM_FEATURES; f++) {
        int32_t d = (int32_t)a[f] - (int32_t)b[f];
        sum += (uint32_t)weight_[f] * (uint32_t)(d * d);
    }
    return (sum + WEIGHT_ONE / 2) / WEIGHT_ONE;
}

void GestureClassifier::classify(const uint8_t features[NUM_FEATURES])
{
    Match m = { NO_GESTURE, UINT32_MAX, NO_GESTURE, UINT32_MAX, NO_GESTURE };

    // Closest template overall.
    for (uint8_t i = 0; i < count_; i++) {
        uint32_t d = distance(features, templates_[i].features);
        if (d < m.bestDistance) {
            m.bestDistance = d;
            m.best         = templates_[i].letter;
        }
    }

    // Closest template of a DIFFERENT letter (variants of the best letter
    // must not count as competition).
    for (uint8_t i = 0; i < count_; i++) {
        if (templates_[i].letter == m.best)
            continue;
        uint32_t d = distance(features, templates_[i].features);
        if (d < m.runnerUpDistance) {
            m.runnerUpDistance = d;
            m.runnerUp         = templates_[i].letter;
        }
    }

    // Thresholds. 64-bit maths so bestDistance x marginPercent cannot overflow.
    bool closeEnough = (m.best != NO_GESTURE) && (m.bestDistance <= maxDistance_);
    bool unambiguous = (uint64_t)m.runnerUpDistance * 100 >= (uint64_t)m.bestDistance * marginPercent_;
    m.accepted = (closeEnough && unambiguous) ? m.best : NO_GESTURE;

    match_ = m;
}

bool GestureClassifier::update(const uint8_t features[NUM_FEATURES], bool allowConfirm)
{
    classify(features);

    // Stability: count how many updates in a row gave the same result.
    if (match_.accepted == candidate_) {
        if (candidateCount_ < stableSamples_)
            candidateCount_++;
    } else {
        candidate_      = match_.accepted;
        candidateCount_ = 1;
    }

    // The gate only holds back NEW letters; dropping back to "no gesture"
    // is always allowed.
    bool gateOpen = allowConfirm || candidate_ == NO_GESTURE;

    if (candidateCount_ >= stableSamples_ && candidate_ != stable_ && gateOpen) {
        stable_ = candidate_;
        return true;
    }
    return false;
}

bool GestureClassifier::setTemplate(char letter, const uint8_t features[NUM_FEATURES])
{
    uint8_t index = count_;
    for (uint8_t i = 0; i < count_; i++) {
        if (templates_[i].letter == letter) {
            index = i;
            break;
        }
    }
    if (index >= MAX_TEMPLATES)
        return false;

    templates_[index].letter = letter;
    for (uint8_t f = 0; f < NUM_FEATURES; f++)
        templates_[index].features[f] = features[f];
    if (index == count_)
        count_++;
    return true;
}

void GestureClassifier::printTemplates() const
{
    printf("# Gesture templates (fingers: 0 = extended, 255 = bent; gravity: 128 = 0 g):\n");
    printf("#   inline constexpr GestureTemplate GESTURE_TEMPLATES[] = {\n");
    printf("#       //       THUMB INDEX MIDDLE RING PINKY  GX   GY   GZ\n");
    for (uint8_t i = 0; i < count_; i++) {
        const uint8_t *v = templates_[i].features;
        printf("#       { '%c', { %3u,  %3u,  %3u,   %3u, %3u,  %3u, %3u, %3u } },\n",
               templates_[i].letter, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    }
    printf("#   };\n");
}
