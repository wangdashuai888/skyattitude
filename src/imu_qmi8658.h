#pragma once
#include <stdint.h>
#include "attitude_filter.h"

// All functions must run on the Arduino/LVGL thread: touch and PMIC share I2C.
bool imu_begin();
void imu_update(uint32_t nowMs);
AttitudeState imu_state();
const char *imu_status(); // short diagnostic suitable for display and web status
const char *imu_diagnostics(); // raw samples and recovery counters, no I2C reads
// Nonblocking: accepts any fresh-sensor request, then waits for two seconds of
// stationary samples in ANY orientation. Current pose becomes zero. Repeated
// pending requests are idempotent. Rejects only unavailable/stale sensor data.
// Startup only calibrates when no valid saved reference exists. Successful level
// and gyro bias persist across power loss (old upright records remain readable).
bool imu_calibrate();
// Match display rotation (0/90/180/270). Changing it requires holding still
// again only if no saved calibration exists for that mounting angle.
void imu_set_mount(uint16_t degrees);
