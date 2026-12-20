#pragma once
#include <stdint.h>

// LVGL 8 view. Call only from the display/LVGL task.
void attitude_view_create();
void attitude_view_update(float pitch, float roll, bool valid, bool calibrating, bool demo, float turnRate = 0, float slip = 0);
void attitude_view_set_style(uint8_t style);
void attitude_view_set_status(const char *text);
void attitude_view_set_battery(int percent, bool charging);
void attitude_view_set_settings_page(bool visible);
void attitude_view_set_rotation(uint16_t degrees);
void attitude_view_set_rotate_cb(void (*cb)());
void attitude_view_set_power_message(const char *message, bool waiting);
void attitude_view_set_power_cb(void (*cb)());
void attitude_view_set_calibrate_cb(bool (*cb)());
void attitude_view_set_face_step_cb(bool (*cb)(int step));
// Raw report: -1 unavailable, 0 release, 1 single, >=2 multi-touch. Returns the
// bounded-error-filtered pointer state. Runs on the same thread as LVGL/I2C.
bool attitude_view_touch_sample(int contacts, uint32_t nowMs, int x = 0, int y = 0);
