// flick_detector.h - Quick wrist flicks -> one of four directions
//
// Used in ASL keyboard mode for space / period / Enter / backspace.
// Directions are in the hand's own frame (see imu.h tip_back_dps /
// tip_thumb_dps), named as if the palm faces down:
//   BACK  = fingertips flick toward the back of the hand (up)
//   PALM  = toward the palm side (down)
//   THUMB = toward the thumb side
//   PINKY = toward the pinky side
//
// How one flick is found (one flick_update() per 10 ms tick):
//   1. A burst starts when the fingertip swing speed goes over min_dps.
//      The hand must be OPEN at that moment (the caller decides what open is).
//   2. During the burst the fastest sample is remembered.
//   3. The burst ends when the speed drops under end_dps. That is the turning
//      point of the flick, so the swing back is not part of it.
//   4. The fastest sample decides the direction. It must lean clearly one way
//      (dominance), and the burst must have been short (max_ticks) - a long
//      fast movement is the arm moving, not a flick.
//   5. Then nothing is detected for cooldown_ticks, which swallows the swing
//      back. So one flick = at most one key.
#ifndef FLICK_DETECTOR_H
#define FLICK_DETECTOR_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    FLICK_NONE = 0,
    FLICK_BACK,
    FLICK_PALM,
    FLICK_THUMB,
    FLICK_PINKY
} flick_dir_t;

// Why a finished burst did or did not count.
typedef enum {
    FLICK_ACCEPTED = 0,
    FLICK_REJECT_NOT_OPEN,    // the hand was not open when the burst started
    FLICK_REJECT_DIAGONAL,    // no clear direction
    FLICK_REJECT_TOO_LONG     // fast for too long: arm movement, not a flick
} flick_result_t;

typedef struct {
    flick_dir_t    dir;       // FLICK_NONE unless result == FLICK_ACCEPTED
    flick_result_t result;
    float          peak_back_dps, peak_thumb_dps;   // the fastest sample
    uint16_t       ticks;     // burst length
} flick_event_t;

typedef struct {
    // Settings (flick_setup)
    float    min_dps, end_dps;
    uint16_t dominance_percent;   // the main direction must be this % of the other (150 = 1.5x)
    uint16_t max_ticks, cooldown_ticks;

    // State
    bool     in_burst;
    bool     open_at_start;
    uint16_t burst_ticks;
    uint16_t cooldown;
    float    peak_back, peak_thumb, peak_sq;
} flick_detector_t;

void flick_setup(flick_detector_t *fd, float min_dps, float end_dps, uint16_t dominance_percent,
                 uint16_t max_ticks, uint16_t cooldown_ticks);

// Forget any burst in progress (e.g. on a mode change).
void flick_reset(flick_detector_t *fd);

// Call every tick. Returns true when a burst has just finished; *ev then says
// whether it counted (ev->result) and which way (ev->dir).
bool flick_update(flick_detector_t *fd, float back_dps, float thumb_dps, bool hand_open,
                  flick_event_t *ev);

const char *flick_dir_name(flick_dir_t dir);
const char *flick_result_name(flick_result_t result);

#endif
