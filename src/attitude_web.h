#pragma once
#include <stdint.h>

struct AttitudeSettings {
    uint8_t brightness = 200;
    uint16_t rotation = 0;
    bool demo = false;
    uint8_t style = 0; // Classic, Glass, Vintage, Night, Tilt, Boeing, Airbus, Cessna
    bool reversePitch = false;
    bool reverseRoll = false;
};

// All calls belong to the Arduino loop thread. No display or I2C access here.
void attitude_web_begin();
void attitude_web_loop();
const AttitudeSettings &attitude_web_settings();
bool attitude_web_save_style(uint8_t style);
bool attitude_web_save_rotation(uint16_t rotation);
void attitude_web_publish(float pitch, float roll, bool valid, bool calibrating, int batteryPercent, float turnRate = 0, float slip = 0);
void attitude_web_set_calibrate_cb(bool (*cb)());
void attitude_web_set_sensor_status(const char *message);
const char *attitude_web_status();
bool attitude_web_is_online();
bool attitude_web_update_busy();
