#include <Arduino.h>
#include <math.h>
#include <string.h>
#include "config.h"
#include "display.h"
#include "battery.h"
#include "imu_qmi8658.h"
#include "attitude_view.h"
#include "attitude_web.h"

static bool displayReady = false;
static bool sensorReady = false;
static uint32_t lastSensorRetry = 0, lastFrame = 0, lastBattery = 0;
static int batteryPercent = -1;
static uint8_t appliedBrightness = 0;
static uint16_t appliedRotation = 65535;

static bool stepFace(int step) {
    const uint8_t style = (attitude_web_settings().style + step + 8) % 8;
    if (!attitude_web_save_style(style)) return false;
    attitude_view_set_style(style);
    return true;
}

static bool calibrate() {
    if (attitude_web_settings().demo) return false;
    // A release may arrive immediately after a slow full-screen redraw. Refresh
    // the shared-bus sensor on this thread before checking sample freshness.
    if (sensorReady) imu_update(millis());
    return imu_calibrate();
}

void setup() {
    Serial.begin(115200);
    Serial.printf("\nSkyAttitude %s — standalone attitude prototype\n", FW_VERSION);
    battery_begin();
    displayReady = display::begin();
    if (displayReady) {
        attitude_view_create();
        attitude_view_set_calibrate_cb(calibrate);
        attitude_view_set_face_step_cb(stepFace);
    }
    sensorReady = imu_begin();
    attitude_web_set_calibrate_cb(calibrate);
    attitude_web_begin();
}

void loop() {
    const uint32_t now = millis();
    const auto &settings = attitude_web_settings();
    if (settings.rotation != appliedRotation) {
        if (displayReady) display::setRotation(settings.rotation);
        appliedRotation = displayReady ? display::rotation() : settings.rotation;
        imu_set_mount(appliedRotation);
    }
    if (settings.brightness != appliedBrightness) {
        if (displayReady) display::setBrightness(settings.brightness);
        appliedBrightness = settings.brightness;
    }
    // All shared I2C devices run on this loop, never from a network task.
    if (!sensorReady && now - lastSensorRetry >= 5000) {
        lastSensorRetry = now;
        sensorReady = imu_begin();
    }
    if (sensorReady) imu_update(now);
    if (now - lastBattery >= 2000) {
        lastBattery = now;
        batteryPercent = battery_present() ? battery_percent() : -1;
    }
    if (now - lastFrame >= 33) {
        lastFrame = now;
        AttitudeState state = imu_state();
        if (settings.demo) {
            const float t = now * 0.001f;
            state.pitch = 15.0f * sinf(t * 0.43f);
            state.roll = 35.0f * sinf(t * 0.61f);
            state.turnRate = 3.0f * sinf(t * 0.61f);
            state.slip = 8.0f * sinf(t * 0.37f);
            state.valid = true;
            state.calibrating = false;
        }
        // Map board tilt to the aircraft pitch convention at the display boundary.
        const float pitch = settings.reversePitch ? state.pitch : 0.0f - state.pitch;
        attitude_web_publish(pitch, state.roll, state.valid,
                             state.calibrating, batteryPercent, state.turnRate, state.slip);
        attitude_web_set_sensor_status(imu_status());
        if (displayReady) {
            attitude_view_set_style(settings.style);
            attitude_view_update(pitch, state.roll, state.valid,
                                 state.calibrating, settings.demo, state.turnRate, state.slip);
            const char *network = attitude_web_status();
            attitude_view_set_status(!settings.demo && (!state.valid || state.calibrating) ? imu_status() :
                strstr(network, "http://") ? "skyattitude.local" :
                strstr(network, "Wi-Fi setup:") ? "AP: SkyAttitude-Setup" : "Wi-Fi connecting");
        }
    }
    if (displayReady) display::loop();
    attitude_web_loop();
    delay(1);
}
