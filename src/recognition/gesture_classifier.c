// gesture_classifier.c - ASL letter recognition with a trained random forest
#include "gesture_classifier.h"

#include "trained_model_data.h"

#define REST_CLASS '_'   // the forest's "not a letter" class

void gesture_setup(gesture_classifier_t *gc, uint8_t min_pct, uint8_t min_gap, uint16_t stable_samples)
{
    gc->min_pct        = min_pct;
    gc->min_gap        = min_gap;
    gc->stable_samples = (stable_samples == 0) ? 1 : stable_samples;
    gesture_reset(gc);
}

void gesture_reset(gesture_classifier_t *gc)
{
    gc->match = (gesture_match_t){ GESTURE_NONE, 0, GESTURE_NONE, 0, GESTURE_NONE };
    gc->candidate       = GESTURE_NONE;
    gc->candidate_count = 0;
    gc->stable          = GESTURE_NONE;
}

static char letter_of(int cls)
{
    return (cls < 0 || MODEL_CLASSES[cls] == REST_CLASS) ? GESTURE_NONE : MODEL_CLASSES[cls];
}

static uint8_t vote_pct(uint16_t votes)
{
    return (uint8_t)((votes * 100u + MODEL_NUM_TREES / 2) / MODEL_NUM_TREES);
}

static void classify(gesture_classifier_t *gc, const uint8_t features[NUM_FEATURES])
{
    // Each tree: at a split node go left if feature <= threshold, else right,
    // until a leaf (feature index -1), which names the tree's class.
    uint16_t votes[MODEL_NUM_CLASSES] = { 0 };
    for (uint16_t t = 0; t < MODEL_NUM_TREES; t++) {
        uint16_t n = MODEL_TREE_ROOT[t];
        while (MODEL_FEATURE[n] >= 0)
            n = (features[MODEL_FEATURE[n]] <= MODEL_THRESHOLD[n]) ? MODEL_LEFT[n] : MODEL_RIGHT[n];
        votes[MODEL_LEAF_CLASS[n]]++;
    }

    // Top two classes (a tie goes to the lower index, same as train.py).
    int best = 0, second = -1;
    for (int c = 1; c < MODEL_NUM_CLASSES; c++) {
        if (votes[c] > votes[best]) {
            second = best;
            best   = c;
        } else if (second < 0 || votes[c] > votes[second]) {
            second = c;
        }
    }
    if (second >= 0 && votes[second] == 0)
        second = -1;   // no other class got a vote

    gesture_match_t m;
    m.best          = letter_of(best);
    m.best_pct      = vote_pct(votes[best]);
    m.runner_up     = letter_of(second);
    m.runner_up_pct = (second < 0) ? 0 : vote_pct(votes[second]);

    bool confident = m.best_pct >= gc->min_pct && m.best_pct >= m.runner_up_pct + gc->min_gap;
    m.accepted = (m.best != GESTURE_NONE && confident) ? m.best : GESTURE_NONE;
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
