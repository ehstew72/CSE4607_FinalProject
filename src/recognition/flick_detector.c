// flick_detector.c - see flick_detector.h
#include "flick_detector.h"

#include <math.h>
#include <string.h>

void flick_setup(flick_detector_t *fd, float min_dps, float end_dps, uint16_t dominance_percent,
                 uint16_t max_ticks, uint16_t cooldown_ticks)
{
    memset(fd, 0, sizeof(*fd));
    fd->min_dps           = min_dps;
    fd->end_dps           = end_dps;
    fd->dominance_percent = dominance_percent;
    fd->max_ticks         = max_ticks;
    fd->cooldown_ticks    = cooldown_ticks;
}

void flick_reset(flick_detector_t *fd)
{
    fd->in_burst = false;
    fd->cooldown = 0;
}

// Direction of the fastest sample, or FLICK_NONE if it leans no clear way.
static flick_dir_t pick_direction(const flick_detector_t *fd)
{
    float b = fabsf(fd->peak_back), t = fabsf(fd->peak_thumb);
    float k = fd->dominance_percent / 100.0f;
    if (b >= t * k) return fd->peak_back  > 0 ? FLICK_BACK  : FLICK_PALM;
    if (t >= b * k) return fd->peak_thumb > 0 ? FLICK_THUMB : FLICK_PINKY;
    return FLICK_NONE;
}

bool flick_update(flick_detector_t *fd, float back_dps, float thumb_dps, bool hand_open,
                  flick_event_t *ev)
{
    float sq = back_dps * back_dps + thumb_dps * thumb_dps;

    if (!fd->in_burst) {
        if (fd->cooldown > 0) {   // swallowing the swing back of the last flick
            fd->cooldown--;
            return false;
        }
        if (sq < fd->min_dps * fd->min_dps)
            return false;
        fd->in_burst      = true;
        fd->open_at_start = hand_open;
        fd->burst_ticks   = 0;
        fd->peak_sq       = 0;
    }

    fd->burst_ticks++;
    if (sq > fd->peak_sq) {
        fd->peak_sq    = sq;
        fd->peak_back  = back_dps;
        fd->peak_thumb = thumb_dps;
    }
    if (sq >= fd->end_dps * fd->end_dps)
        return false;             // still swinging

    // Burst over: decide.
    fd->in_burst = false;
    fd->cooldown = fd->cooldown_ticks;

    ev->peak_back_dps  = fd->peak_back;
    ev->peak_thumb_dps = fd->peak_thumb;
    ev->ticks          = fd->burst_ticks;
    ev->dir            = FLICK_NONE;
    if (!fd->open_at_start)
        ev->result = FLICK_REJECT_NOT_OPEN;
    else if (fd->burst_ticks > fd->max_ticks)
        ev->result = FLICK_REJECT_TOO_LONG;
    else if ((ev->dir = pick_direction(fd)) == FLICK_NONE)
        ev->result = FLICK_REJECT_DIAGONAL;
    else
        ev->result = FLICK_ACCEPTED;
    return true;
}

const char *flick_dir_name(flick_dir_t dir)
{
    static const char *const NAMES[] = { "none", "back", "palm", "thumb", "pinky" };
    return ((unsigned)dir < sizeof(NAMES) / sizeof(NAMES[0])) ? NAMES[dir] : "?";
}

const char *flick_result_name(flick_result_t result)
{
    static const char *const NAMES[] = { "accepted", "hand not open", "no clear direction", "too long" };
    return ((unsigned)result < sizeof(NAMES) / sizeof(NAMES[0])) ? NAMES[result] : "?";
}
