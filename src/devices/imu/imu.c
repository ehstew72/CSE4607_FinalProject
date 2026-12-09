// =============================================================================
// imu.c - implementation of the high-level IMU interface (see imu.h).
//
// PURPOSE
//   - imu_init():   one try to find the BNO08x on I2C and enable the reports
//                   chosen in imu_config.h (k_reports[] table below).
//   - imu_update(): drain every waiting report and copy it into imu_data_t
//                   (handle_report() below). Re-enables reports after a sensor
//                   reset, because a reset clears them.
//   - imu_alive():  false once no report has arrived for IMU_TIMEOUT_MS, so the
//                   app can pause instead of using stale values.
//
//   - hand pose (palm/finger direction) from the quaternion, then the ADDED
//     section: pose smoothing + stillness check from the gyro.
//
// CURRENT SETUP
//   Handles Game Rotation Vector, Gravity and Gyroscope (calibrated) only.
// =============================================================================
#include "imu.h"

#include <stdio.h>
#include <math.h>
#include "pico/stdlib.h"

#define RAD2DEG (180.0f / (float)M_PI)

// Reports to turn on. Sensor IDs are plain numbers, NOT bit flags, so each is
// enabled with its own call. Rows whose rate is OFF are skipped.
static const struct {
    sh2_SensorId_t id;
    uint32_t hz;
    const char *name;
} k_reports[] = {
    { SH2_GAME_ROTATION_VECTOR, IMU_GAME_ROTATION_VECTOR_HZ, "game rotation vector" },
    { SH2_GRAVITY,              IMU_GRAVITY_HZ,              "gravity" },
    { SH2_GYROSCOPE_CALIBRATED, IMU_GYROSCOPE_CALIBRATED_HZ, "gyroscope" },
};

static void enable_reports(void) {
    for (unsigned n = 0; n < sizeof k_reports / sizeof k_reports[0]; n++) {
        if (k_reports[n].hz == 0) continue;
        if (!bno08x_enable_report(k_reports[n].id, 1000000u / k_reports[n].hz))
            printf("# Could not enable IMU report: %s\n", k_reports[n].name);
    }
}

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

bool imu_init(imu_data_t *d, const bno08x_config_t *cfg) {
    *d = (imu_data_t){0};
    if (!bno08x_init(cfg))
        return false;
    printf("# BNO08x ready at 0x%02X\n", cfg->addr);
    enable_reports();
    d->last_report_ms = now_ms();   // counts as a reading: gives the first one time to arrive
    return true;
}

bool imu_alive(const imu_data_t *d) {
    return now_ms() - d->last_report_ms < IMU_TIMEOUT_MS;
}

static inline void set_vec3(imu_vec3_t *dst, float x, float y, float z) {
    dst->x = x; dst->y = y; dst->z = z;
}

// Copy one decoded report into *d. Only the v->un field matching sensorId is valid.
static void handle_report(imu_data_t *d, const sh2_SensorValue_t *v) {
    switch (v->sensorId) {

    case SH2_GAME_ROTATION_VECTOR: {
        const sh2_RotationVector_t *q = &v->un.gameRotationVector;
        d->quat = (imu_quat_t){ q->real, q->i, q->j, q->k };
        d->accuracy = v->status;   // already just the 2 accuracy bits (0..3)
        if (!d->heading_set) imu_zero_heading(d);   // first reading sets "away"
        break;
    }
    case SH2_GRAVITY:
        set_vec3(&d->gravity, v->un.gravity.x, v->un.gravity.y, v->un.gravity.z);
        break;
    case SH2_GYROSCOPE_CALIBRATED:
        set_vec3(&d->gyro, v->un.gyroscope.x, v->un.gyroscope.y, v->un.gyroscope.z);
        break;

    default:
        break;   // a report we don't handle - ignore it
    }
}

static void update_pose_and_stillness(imu_data_t *d);   // ADDED section, below

void imu_update(imu_data_t *d) {
    // If the sensor reset itself, its report settings are gone - turn them back on.
    if (bno08x_was_reset()) {
        printf("# BNO08x reset, re-enabling reports\n");
        enable_reports();
        d->heading_set = false;   // its yaw restarts from 0, so the old "away" is wrong
    }

    // Drain every reading that's waiting.
    sh2_SensorValue_t v;
    while (bno08x_poll(&v)) {
        handle_report(d, &v);
        d->last_report_ms = now_ms();
    }

    update_pose_and_stillness(d);   // ADDED
}

// ---------------------------------------------------------------------------
// Hand pose: which way the palm and the fingers point in the room.
//
// The Game Rotation Vector quaternion turns any direction on the sensor into
// a direction in the room (Z = up). Up/down are locked to gravity and never
// drift. Away/toward/left/right need a reference: "away" is wherever the
// fingers pointed when the heading was zeroed (first reading after start-up,
// or press 'z' in the serial monitor). That reference drifts slowly and does
// not follow you if you turn your body, so re-zero now and then.
// ---------------------------------------------------------------------------

// How the IMU sits on the hand. Check: hand flat, palm down, fingers pointing
// away from you, press 'z' -> should read "palm down, fingers away".
// If palm/fingers come out swapped or flipped, change these two.
// CHANGED (ASL glove): on our glove the IMU's +X points back toward the wrist
// (fingers-up read as "down", palm left/right and toward/away were swapped),
// so the finger axis is -X. Alex's original was { 1, 0, 0 }.
static const float k_finger_axis[3] = { -1, 0, 0 };  // -X runs out along the fingers
static const float k_palm_axis[3]   = { 0, 0, -1 };  // -Z comes out of the palm (chip side
                                                     //  faces out of the back of the hand)

#define POSE_MIN_COS 0.8f   // within ~37 deg of a direction, else "between"; raise for stricter

// Sensor-frame direction -> room-frame direction (Z up), using the quaternion.
static void to_room(const imu_quat_t *q, const float v[3], float out[3]) {
    float r = q->r, i = q->i, j = q->j, k = q->k;
    out[0] = (1 - 2 * (j * j + k * k)) * v[0] + 2 * (i * j - r * k) * v[1] + 2 * (i * k + r * j) * v[2];
    out[1] = 2 * (i * j + r * k) * v[0] + (1 - 2 * (i * i + k * k)) * v[1] + 2 * (j * k - r * i) * v[2];
    out[2] = 2 * (i * k - r * j) * v[0] + 2 * (j * k + r * i) * v[1] + (1 - 2 * (i * i + j * j)) * v[2];
}

bool imu_zero_heading(imu_data_t *d) {
    float f[3];
    to_room(&d->quat, k_finger_axis, f);
    if (f[0] * f[0] + f[1] * f[1] < 0.25f) return false;   // fingers ~vertical: no heading to take
    d->heading0 = atan2f(f[1], f[0]);
    d->heading_set = true;
    return true;
}

// Room direction of one sensor axis, relative to the zeroed heading
// (unit length): x = away, y = left, z = up.
static imu_vec3_t room_vec(const imu_data_t *d, const float axis[3]) {
    float w[3];
    to_room(&d->quat, axis, w);
    float c = cosf(d->heading0), s = sinf(d->heading0);
    return (imu_vec3_t){ c * w[0] + s * w[1], -s * w[0] + c * w[1], w[2] };
}

// Which of the 6 room directions v is closest to, or BETWEEN if none is close.
static imu_dir_t classify(imu_vec3_t v) {
    float a[3] = { v.x, v.y, v.z };
    int n = 0;
    for (int m = 1; m < 3; m++)
        if (fabsf(a[m]) > fabsf(a[n])) n = m;
    if (fabsf(a[n]) < POSE_MIN_COS) return IMU_DIR_BETWEEN;

    static const imu_dir_t pos[3] = { IMU_DIR_AWAY,   IMU_DIR_LEFT,  IMU_DIR_UP };
    static const imu_dir_t neg[3] = { IMU_DIR_TOWARD, IMU_DIR_RIGHT, IMU_DIR_DOWN };
    return a[n] >= 0 ? pos[n] : neg[n];
}

// Pose from this instant's reading (unsmoothed - use d->pose instead).
// Also fills d->finger_dir / d->palm_dir.
static imu_pose_t raw_pose(imu_data_t *d) {
    imu_pose_t p = { IMU_DIR_BETWEEN, IMU_DIR_BETWEEN };
    if (d->heading_set) {
        d->finger_dir = room_vec(d, k_finger_axis);
        d->palm_dir   = room_vec(d, k_palm_axis);
        p.fingers = classify(d->finger_dir);
        p.palm    = classify(d->palm_dir);
    }
    return p;
}

// ===========================================================================
// ADDED: pose smoothing + stillness check. Fills d->pose and d->still.
//
//   Smoothing: d->pose only switches once the raw pose has stayed the same
//   for POSE_HOLD_MS, so it doesn't flicker on the edge between two zones.
//
//   Stillness: d->still is true once the gyro has stayed under STILL_DEG_S
//   for STILL_MS. Letter code should only accept a letter while d->still is
//   true, so letters the hand passes through between signs are ignored.
//   To tune STILL_DEG_S: watch the gyro values while holding a sign.
// ===========================================================================
#define POSE_HOLD_MS  50     // new pose must hold this long before d->pose changes
#define STILL_MS      50     // hand must stay still this long before d->still is true
#define STILL_DEG_S   20.0f   // "still" = rotating slower than this, deg/s

// Fingertip swing speed in the hand frame (fills d->tip_back_dps / tip_thumb_dps).
// Fingertip velocity = gyro x finger axis (all in the sensor frame), then split
// along "back of hand" (= -palm axis) and "thumb side" (= finger x palm; for a
// right hand, palm down, fingers away, that points left, where the thumb is).
static void update_tip_swing(imu_data_t *d) {
    const float *f = k_finger_axis, *p = k_palm_axis;
    float w[3] = { d->gyro.x, d->gyro.y, d->gyro.z };
    float v[3] = { w[1] * f[2] - w[2] * f[1], w[2] * f[0] - w[0] * f[2], w[0] * f[1] - w[1] * f[0] };
    float t[3] = { f[1] * p[2] - f[2] * p[1], f[2] * p[0] - f[0] * p[2], f[0] * p[1] - f[1] * p[0] };
    d->tip_back_dps  = -(v[0] * p[0] + v[1] * p[1] + v[2] * p[2]) * RAD2DEG;
    d->tip_thumb_dps =  (v[0] * t[0] + v[1] * t[1] + v[2] * t[2]) * RAD2DEG;
}

// Pointer turn rates in the room frame (fills d->point_right_dps / point_up_dps).
// Right/left = rotation about the room's vertical (turning a laser pointer
// sideways); up/down = how fast the fingertips rise or fall
// (room gyro x room finger direction, vertical part).
static void update_pointer(imu_data_t *d) {
    const float w_s[3] = { d->gyro.x, d->gyro.y, d->gyro.z };
    float w[3], f[3];
    to_room(&d->quat, w_s, w);
    to_room(&d->quat, k_finger_axis, f);
    d->point_right_dps = -w[2] * RAD2DEG;                       // +z rotation = turning left
    d->point_up_dps    = (w[0] * f[1] - w[1] * f[0]) * RAD2DEG;  // z part of w x f
}

static void update_pose_and_stillness(imu_data_t *d) {
    update_tip_swing(d);
    update_pointer(d);

    static imu_pose_t candidate;        // pose waiting to be accepted
    static uint32_t candidate_since;    // when it first appeared (ms)
    static uint32_t last_moving;        // last time the hand was rotating (ms)
    uint32_t now = now_ms();

    imu_pose_t p = raw_pose(d);
    if (p.palm != candidate.palm || p.fingers != candidate.fingers) {
        candidate = p;                  // pose changed: start timing it
        candidate_since = now;
    } else if (now - candidate_since >= POSE_HOLD_MS) {
        d->pose = candidate;            // held long enough: accept it
    }

    if (IMU_GYROSCOPE_CALIBRATED_HZ) {
        float g = d->gyro.x * d->gyro.x + d->gyro.y * d->gyro.y + d->gyro.z * d->gyro.z;
        if (sqrtf(g) * RAD2DEG > STILL_DEG_S) last_moving = now;
        d->still = (now - last_moving >= STILL_MS);
    } else {
        d->still = true;                // no gyro: can't tell, so never block letters
    }
}
// ========================= end of ADDED section ===========================
