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
static bool wifiSetupComplete = false;
static uint8_t appliedBrightness = 0;
static uint16_t appliedRotation = 65535;
static bool settingsPage = false;
enum class Shutdown { Idle, Waiting, CuttingPower };
static Shutdown shutdownState = Shutdown::Idle;
static uint32_t powerPollAt = 0, usbAbsentAt = 0, powerCutAt = 0;
static bool usbAbsent = false;

static void resetShutdown(const char *message = nullptr) {
    shutdownState = Shutdown::Idle;
    usbAbsent = false;
    attitude_view_set_power_message(message, false);
}

static void requestShutdown() {
    if (shutdownState == Shutdown::CuttingPower) return;
    if (shutdownState == Shutdown::Waiting) {
        resetShutdown("Shutdown cancelled");
        return;
    }
    if (attitude_web_update_busy()) {
        resetShutdown("Firmware update in progress");
        return;
    }
    bool usb;
    if (!battery_usb_present(usb)) {
        resetShutdown("Cannot read power controller");
    } else if (!battery_present()) {
        resetShutdown("Unplug USB to turn off");
    } else {
        shutdownState = Shutdown::Waiting;
        attitude_view_set_power_message(usb ? "Unplug USB to shut down" : "Shutting down", true);
    }
}

static void pollShutdown(uint32_t now) {
    if (shutdownState == Shutdown::CuttingPower) {
        if (now - powerCutAt >= 1500) resetShutdown("Power-off did not complete");
        return;
    }
    if (shutdownState != Shutdown::Waiting || now - powerPollAt < 200) return;
    powerPollAt = now;
    if (attitude_web_update_busy()) {
        resetShutdown("Firmware update in progress");
        return;
    }
    bool usb;
    if (!battery_usb_present(usb) || usb) {
        usbAbsent = false;
        attitude_view_set_power_message("Unplug USB to shut down", true);
        return;
    }
    if (!usbAbsent) {
        usbAbsent = true;
        usbAbsentAt = now;
        attitude_view_set_power_message("Shutting down", true);
    }
    // Confirm the USB supply has been absent continuously before cutting power.
    if (now - usbAbsentAt < 500) return;
    if (!battery_shutdown()) {
        resetShutdown("Power-off failed");
        return;
    }
    shutdownState = Shutdown::CuttingPower;
    powerCutAt = now;
    attitude_view_set_power_message("Shutting down", false);
}

static bool stepFace(int step) {
    constexpr int settingsPageIndex = 8;
    if (shutdownState == Shutdown::CuttingPower) return false;
    const int current = settingsPage ? settingsPageIndex : attitude_web_settings().style;
    const uint8_t next = (current + step + 9) % 9;
    if (next != settingsPageIndex && !attitude_web_save_style(next)) return false;
    settingsPage = next == settingsPageIndex;
    resetShutdown(); // Leaving Settings cancels a pending shutdown.
    attitude_view_set_settings_page(settingsPage);
    if (!settingsPage) attitude_view_set_style(next);
    return true;
}

static void rotateScreen() {
    if (shutdownState != Shutdown::Idle) return;
    if (attitude_web_update_busy()) {
        attitude_view_set_power_message("Firmware update in progress", false);
        return;
    }
    const uint16_t next = (attitude_web_settings().rotation + 90) % 360;
    if (!attitude_web_save_rotation(next)) {
        attitude_view_set_power_message("Could not save rotation", false);
        return;
    }
    // The main loop applies rotation to the panel, touch and IMU together.
    attitude_view_set_power_message("Level again after rotation", false);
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
    lastBattery = millis() - 2000;
    displayReady = display::begin();
    if (displayReady) {
        attitude_view_create();
        attitude_view_set_calibrate_cb(calibrate);
        attitude_view_set_face_step_cb(stepFace);
        attitude_view_set_power_cb(requestShutdown);
        attitude_view_set_rotate_cb(rotateScreen);
    }
    sensorReady = imu_begin();
    attitude_web_set_calibrate_cb(calibrate);
    attitude_web_begin();
}

void loop() {
    const uint32_t now = millis();
    pollShutdown(now);
    const auto &settings = attitude_web_settings();
    if (settings.rotation != appliedRotation) {
        if (displayReady) display::setRotation(settings.rotation);
        appliedRotation = displayReady ? display::rotation() : settings.rotation;
        imu_set_mount(appliedRotation);
        if (displayReady) attitude_view_set_rotation(appliedRotation);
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
        if (displayReady)
            attitude_view_set_battery(batteryPercent, batteryPercent >= 0 && battery_charging());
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
        // Map board tilt to aircraft conventions at the display boundary.
        const float pitch = settings.reversePitch ? state.pitch : 0.0f - state.pitch;
        const float roll = settings.reverseRoll ? state.roll : 0.0f - state.roll;
        attitude_web_publish(pitch, roll, state.valid,
                             state.calibrating, batteryPercent, state.turnRate, state.slip);
        attitude_web_set_sensor_status(imu_status());
        if (displayReady) {
            attitude_view_set_style(settings.style);
            attitude_view_update(pitch, roll, state.valid,
                                 state.calibrating, settings.demo, state.turnRate, state.slip);
            const char *network = attitude_web_status();
            wifiSetupComplete = wifiSetupComplete || attitude_web_is_online();
            attitude_view_set_status(strstr(network, "Wi-Fi setup:") ? "AP: SkyAttitude-Setup" :
                wifiSetupComplete ? "" : "Wi-Fi connecting");
        }
    }
    if (displayReady) display::loop();
    attitude_web_loop();
    delay(1);
}
