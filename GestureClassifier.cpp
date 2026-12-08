// GestureClassifier.cpp - Nearest-template ASL letter recognition from finger bend values
#include "GestureClassifier.h"

#include <stdio.h>

static const char *const FINGER_NAMES[NUM_FINGERS] = { "THUMB", "INDEX", "MIDDLE", "RING", "PINKY" };

// Defaults; main.cpp normally overrides these with setThresholds().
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
    reset();
}

void GestureClassifier::setThresholds(uint32_t maxDistance, uint16_t marginPercent, uint16_t stableSamples)
{
    maxDistance_   = maxDistance;
    marginPercent_ = marginPercent;
    stableSamples_ = (stableSamples == 0) ? 1 : stableSamples;
}

void GestureClassifier::reset()
{
    match_          = { NO_GESTURE, UINT32_MAX, NO_GESTURE, UINT32_MAX, NO_GESTURE };
    candidate_      = NO_GESTURE;
    candidateCount_ = 0;
    stable_         = NO_GESTURE;
}

uint32_t GestureClassifier::squaredDistance(const uint8_t a[NUM_FINGERS], const uint8_t b[NUM_FINGERS])
{
    // Largest possible value: 5 x 255^2 = 325,125, which fits easily in 32 bits.
    uint32_t sum = 0;
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        int32_t d = (int32_t)a[f] - (int32_t)b[f];
        sum += (uint32_t)(d * d);
    }
    return sum;
}

void GestureClassifier::classify(const uint8_t fingers[NUM_FINGERS])
{
    Match m = { NO_GESTURE, UINT32_MAX, NO_GESTURE, UINT32_MAX, NO_GESTURE };

    // Closest template overall.
    for (uint8_t i = 0; i < count_; i++) {
        uint32_t d = squaredDistance(fingers, templates_[i].fingers);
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
        uint32_t d = squaredDistance(fingers, templates_[i].fingers);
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

bool GestureClassifier::update(const uint8_t fingers[NUM_FINGERS])
{
    classify(fingers);

    // Stability: count how many updates in a row gave the same result.
    if (match_.accepted == candidate_) {
        if (candidateCount_ < stableSamples_)
            candidateCount_++;
    } else {
        candidate_      = match_.accepted;
        candidateCount_ = 1;
    }

    if (candidateCount_ >= stableSamples_ && candidate_ != stable_) {
        stable_ = candidate_;
        return true;
    }
    return false;
}

bool GestureClassifier::setTemplate(char letter, const uint8_t fingers[NUM_FINGERS])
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
    for (uint8_t f = 0; f < NUM_FINGERS; f++)
        templates_[index].fingers[f] = fingers[f];
    if (index == count_)
        count_++;
    return true;
}

void GestureClassifier::printTemplates() const
{
    printf("# Gesture templates (0 = extended, 255 = bent):\n");
    printf("#   const GestureTemplate GESTURE_TEMPLATES[] = {\n");
    printf("#       //       %-5s %-5s %-6s %-4s %-5s\n",
           FINGER_NAMES[0], FINGER_NAMES[1], FINGER_NAMES[2], FINGER_NAMES[3], FINGER_NAMES[4]);
    for (uint8_t i = 0; i < count_; i++) {
        const uint8_t *v = templates_[i].fingers;
        printf("#       { '%c', { %3u,  %3u,  %3u,   %3u, %3u } },\n",
               templates_[i].letter, v[0], v[1], v[2], v[3], v[4]);
    }
    printf("#   };\n");
}
