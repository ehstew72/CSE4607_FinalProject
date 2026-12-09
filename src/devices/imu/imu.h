// =============================================================================
// imu.h - high-level IMU interface, built on the bno08x driver.
//
// PURPOSE
//   Hides the SH-2 details from main(): find the sensor, turn on the reports
//   chosen in imu_config.h, read them, and keep the latest values in one
//   imu_data_t struct. Also works out the hand pose (palm/finger direction)
//   and whether the hand is holding still.
//
// THE IMU IS REQUIRED
//   There is no reconnecting. main() retries imu_init() until the sensor
//   answers; after that, imu_alive() goes false if it stops sending, and the
//   app pauses until the glove is reset.
//
// TYPICAL USE
//   imu_data_t imu;
//   while (!imu_init(&imu, &cfg)) sleep_ms(1000);   // once, at start-up
//   while (1) {
//       imu_update(&imu);        // as often as possible
//       if (!imu_alive(&imu)) ... pause ...
//       if (imu.still) ... use imu.pose.palm / imu.pose.fingers ...
//   }
// =============================================================================
#ifndef IMU_H
#define IMU_H

#include <stdbool.h>
#include <stdint.h>
#include "bno08x.h"
#include "imu_config.h"

typedef struct { float x, y, z; } imu_vec3_t;
typedef struct { float r, i, j, k; } imu_quat_t;   // r = real part

// Hand pose: which way the palm and the fingers point in the room (from the
// quaternion). Up/down are locked to gravity; away/toward/left/right are
// relative to the heading set by imu_zero_heading(). BETWEEN = tilted between
// two directions, or heading not zeroed yet. See the pose section of imu.c.
typedef enum {
    IMU_DIR_BETWEEN = 0,
    IMU_DIR_UP, IMU_DIR_DOWN,
    IMU_DIR_AWAY, IMU_DIR_TOWARD,
    IMU_DIR_LEFT, IMU_DIR_RIGHT,
} imu_dir_t;

typedef struct { imu_dir_t palm, fingers; } imu_pose_t;

// Latest value of each enabled report. A field stays 0 if its report is OFF.
typedef struct {
    uint32_t last_report_ms;     // when the last reading arrived (ms since boot)

    // From the Game Rotation Vector
    imu_quat_t quat;             // unit quaternion: the real orientation data
    uint8_t accuracy;           // status bits: 0 = unreliable ... 3 = high
    float heading0;              // room heading counted as "away" (set by imu_zero_heading)
    bool heading_set;

    imu_vec3_t gravity;          // m/s^2, "down" in the sensor frame (Gravity report)
    imu_vec3_t gyro;             // rad/s (Gyroscope calibrated report)

    // Where the fingers / palm point in the room, unit length:
    // x = away, y = left, z = up. The pose is picked from these; use them to
    // see how close a sign sits to a zone edge (+-0.8 = POSE_MIN_COS).
    imu_vec3_t finger_dir, palm_dir;

    // How fast the fingertips swing, deg/s, from the gyro, in the HAND's own
    // frame (so it works whichever way the hand points). Twisting the forearm
    // (rotation along the fingers) does not count. Used for flick keys.
    float tip_back_dps;          // + = toward the back of the hand (up, palm down), - = palm side
    float tip_thumb_dps;         // + = toward the thumb side, - = pinky side

    // How fast the direction the fingers point turns, deg/s, in the ROOM
    // (gravity-aligned, so rolling the wrist does not move it). Like aiming a
    // laser pointer. Used for the air mouse.
    float point_right_dps;       // + = turning right, - = left (rotation about the vertical)
    float point_up_dps;          // + = tilting up, - = down (fingertips rising / falling)

    // ADDED: worked out by imu_update() (see the ADDED section in imu.c)
    imu_pose_t pose;             // smoothed: only changes after a new pose holds POSE_HOLD_MS (imu.c)
    bool still;                  // hand has barely rotated for STILL_MS (imu.c).
                                 // Letter code: only accept a letter while this is true.
} imu_data_t;

// Clear *d, try ONCE to find the sensor and enable every report turned on in
// imu_config.h. Returns false if it did not answer (takes ~0.4 s: it resets
// the chip). The caller decides whether to retry.
bool imu_init(imu_data_t *d, const bno08x_config_t *cfg);

// True while reports keep arriving. False once none has come for
// IMU_TIMEOUT_MS (imu_config.h): the sensor stopped answering, and every value
// in imu_data_t is stale.
bool imu_alive(const imu_data_t *d);

// Call often from the main loop. Reads every waiting report into *d,
// re-enables reports if the sensor reset itself, and updates d->pose / d->still.
void imu_update(imu_data_t *d);

// Make the direction the fingers point right now "away". Done automatically on
// the first reading and after a sensor reset. Returns false (nothing changed)
// if the fingers point nearly straight up or down.
bool imu_zero_heading(imu_data_t *d);

#endif
