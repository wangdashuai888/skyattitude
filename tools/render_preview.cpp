// Headless preview of the exact LVGL instrument used by the ESP32 firmware.
#include "attitude_view.h"
#include "touch_samples.h"
#include "config.h"
#include <lvgl.h>
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string>
#include <vector>

static lv_color_t framebuffer[SCREEN_W * SCREEN_H];
static lv_color_t drawbuffer[SCREEN_W * 24];
static int calibrationCalls = 0;
static bool acceptCalibration = true;
static bool calibrate() { ++calibrationCalls; return acceptCalibration; }
static TouchSamples<> frameTouchSamples;
static bool simulateFrameTouch = false;
static uint32_t frameTouchStart = 0, frameTouchLast = 0;
static int callsBeforeFrame = 0;

static void flush(lv_disp_drv_t *display, const lv_area_t *area, lv_color_t *pixels) {
    if (simulateFrameTouch) {
        // A24-line strip costs10ms in this harness: a full frame roughly200ms.
        lv_tick_inc(10);
        const uint32_t now = lv_tick_get();
        if (now - frameTouchLast >= 20) {
            frameTouchLast = now;
            const int contacts = now - frameTouchStart <= 1100 ? 1 : 0;
            assert(frameTouchSamples.add({contacts, 233, 233, now}));
        }
        assert(calibrationCalls == callsBeforeFrame); // no callbacks during draw
    }
    for (int y = area->y1; y <= area->y2; ++y)
        for (int x = area->x1; x <= area->x2; ++x)
            framebuffer[y * SCREEN_W + x] = *pixels++;
    lv_disp_flush_ready(display);
}

static void little(std::vector<uint8_t> &bytes, size_t offset, uint32_t value, int count) {
    for (int i = 0; i < count; ++i) bytes[offset + i] = static_cast<uint8_t>(value >> (8 * i));
}

static bool screenshot(const std::string &path) {
    const int stride = (SCREEN_W * 3 + 3) & ~3;
    std::vector<uint8_t> bytes(54 + stride * SCREEN_H, 0);
    bytes[0] = 'B'; bytes[1] = 'M';
    little(bytes, 2, static_cast<uint32_t>(bytes.size()), 4);
    little(bytes, 10, 54, 4); little(bytes, 14, 40, 4);
    little(bytes, 18, SCREEN_W, 4); little(bytes, 22, SCREEN_H, 4);
    little(bytes, 26, 1, 2); little(bytes, 28, 24, 2);
    little(bytes, 34, stride * SCREEN_H, 4);
    for (int y = 0; y < SCREEN_H; ++y) {
        for (int x = 0; x < SCREEN_W; ++x) {
            const uint32_t rgb = lv_color_to32(framebuffer[y * SCREEN_W + x]);
            const size_t offset = 54 + (SCREEN_H - 1 - y) * stride + x * 3;
            bytes[offset] = rgb & 0xFF;
            bytes[offset + 1] = (rgb >> 8) & 0xFF;
            bytes[offset + 2] = (rgb >> 16) & 0xFF;
        }
    }
    FILE *file = fopen(path.c_str(), "wb");
    if (!file) return false;
    const bool ok = fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    fclose(file);
    return ok;
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "Usage: render-preview OUTPUT_DIRECTORY\n"); return 2; }
    lv_init();
    lv_disp_draw_buf_t buffer;
    lv_disp_draw_buf_init(&buffer, drawbuffer, nullptr, SCREEN_W * 24);
    lv_disp_drv_t display;
    lv_disp_drv_init(&display);
    display.hor_res = SCREEN_W;
    display.ver_res = SCREEN_H;
    display.draw_buf = &buffer;
    display.flush_cb = flush;
    lv_disp_t *registered = lv_disp_drv_register(&display);
    if (!registered) return 3;
    attitude_view_create();
    struct Scene { const char *name; float pitch, roll; bool valid, calibrating, demo; const char *status; };
    const Scene scenes[] = {
        {"level", 0, 0, true, false, false, "Wi-Fi: 192.168.1.123"},
        {"pitch-bank", 12, 28, true, false, false, "AP: SkyAttitude-Setup"},
        {"invalid", 0, 0, false, false, false, "Sensor not detected"},
        {"demo", -8, -35, true, false, true, "Simulated attitude"},
        {"calibrating", 0, 0, false, true, false, "Keep the device still"},
    };
    for (const auto &scene : scenes) {
        attitude_view_update(scene.pitch, scene.roll, scene.valid, scene.calibrating, scene.demo);
        attitude_view_set_status(scene.status);
        lv_tick_inc(20);
        lv_refr_now(registered);
        const std::string path = std::string(argv[1]) + "/" + scene.name + ".bmp";
        if (!screenshot(path)) { fprintf(stderr, "Could not write %s\n", path.c_str()); return 4; }
        printf("Rendered %s\n", path.c_str());
    }
    const char *styles[]={"classic","glass","vintage","night","tilt-right","boeing","airbus","cessna"};
    for (uint8_t style=0;style<8;++style) {
        attitude_view_set_style(style);
        attitude_view_update(8,30,true,false,false,0,0);
        attitude_view_set_status("skyattitude.local");
        lv_refr_now(registered);
        if (!screenshot(std::string(argv[1])+"/"+styles[style]+".bmp")) return 4;
    }
    attitude_view_set_style(4);
    attitude_view_update(0,-30,true,false,false,0,0);
    lv_refr_now(registered); if (!screenshot(std::string(argv[1])+"/tilt-left.bmp")) return 4;
    attitude_view_update(0,0,false,false,false);
    lv_refr_now(registered); if (!screenshot(std::string(argv[1])+"/tilt-invalid.bmp")) return 4;
    attitude_view_update(0,25,true,false,true,0,0);
    lv_refr_now(registered); if (!screenshot(std::string(argv[1])+"/tilt-demo.bmp")) return 4;
    attitude_view_set_style(0);
    // Exercise the actual raw-touch -> view -> calibration callback integration,
    // not just static strings that happen to resemble the gesture feedback.
    attitude_view_update(0, 0, true, false, false);
    attitude_view_set_status("skyattitude.local");
    attitude_view_set_calibrate_cb(calibrate);
    const auto capture = [&](const char *name) {
        lv_refr_now(registered);
        return screenshot(std::string(argv[1]) + "/" + name + ".bmp");
    };
    uint32_t now = lv_tick_get();
    for (uint32_t elapsed = 0; elapsed <= 1000; elapsed += 20) {
        assert(attitude_view_touch_sample(1, now + elapsed));
        if (elapsed == 400 && !capture("touch-holding")) return 4;
    }
    assert(calibrationCalls == 0);
    if (!capture("touch-release")) return 4;
    assert(!attitude_view_touch_sample(0, now + 1020));
    assert(calibrationCalls == 1);
    if (!capture("touch-accepted")) return 4;
    attitude_view_touch_sample(0, now + 1040);
    assert(calibrationCalls == 1);
    acceptCalibration = false;
    now += 1200;
    for (uint32_t elapsed = 0; elapsed <= 1000; elapsed += 20)
        attitude_view_touch_sample(1, now + elapsed);
    attitude_view_touch_sample(0, now + 1020);
    assert(calibrationCalls == 2);
    if (!capture("touch-refused")) return 4;
    // Real LVGL frames, with raw reports acquired in flush and consumed only
    // after lv_refr_now returns, matching the firmware's between-strip pipeline.
    acceptCalibration = true;
    const int beforeMovingHold = calibrationCalls;
    frameTouchStart = now + 2000;
    lv_tick_inc(frameTouchStart - lv_tick_get());
    frameTouchLast = frameTouchStart;
    simulateFrameTouch = true;
    for (int frame = 0; frame < 10; ++frame) {
        callsBeforeFrame = calibrationCalls;
        attitude_view_update(static_cast<float>(frame), static_cast<float>(frame * 3), true, false, false);
        lv_refr_now(registered);
        TouchSample sample;
        while (frameTouchSamples.next(sample))
            attitude_view_touch_sample(sample.contacts, sample.timeMs);
    }
    simulateFrameTouch = false;
    assert(calibrationCalls == beforeMovingHold + 1);
    if (!capture("touch-moving-frame")) return 4;
    attitude_view_set_status("");
    attitude_view_set_battery(72, true);
    if (!capture("battery-footer")) return 4;
    attitude_view_set_settings_page(true);
    attitude_view_set_rotation(90);
    if (!capture("settings-screen")) return 4;
    static int powerCalls = 0;
    static int rotateCalls = 0;
    attitude_view_set_power_cb([]() { ++powerCalls; });
    attitude_view_set_rotate_cb([]() { ++rotateCalls; });
    now = lv_tick_get() + 2000;
    const int beforePowerHold = calibrationCalls;
    for (uint32_t elapsed = 0; elapsed <= 1100; elapsed += 20)
        attitude_view_touch_sample(1, now + elapsed, SCREEN_W / 2, SCREEN_H / 2 + UI_S(70));
    attitude_view_touch_sample(0, now + 1120);
    assert(powerCalls == 0 && calibrationCalls == beforePowerHold);
    now += 1200;
    for (uint32_t elapsed = 0; elapsed <= 1100; elapsed += 20)
        attitude_view_touch_sample(1, now + elapsed, SCREEN_W / 2, SCREEN_H / 2 + UI_S(28));
    assert(powerCalls == 0);
    attitude_view_touch_sample(0, now + 1120);
    attitude_view_touch_sample(0, now + 1140);
    assert(powerCalls == 1 && calibrationCalls == beforePowerHold);
    now += 1200;
    for (uint32_t elapsed = 0; elapsed <= 1100; elapsed += 20)
        attitude_view_touch_sample(1, now + elapsed, SCREEN_W / 2, SCREEN_H / 2 - UI_S(76));
    assert(rotateCalls == 0);
    attitude_view_touch_sample(0, now + 1120);
    assert(rotateCalls == 1 && powerCalls == 1 && calibrationCalls == beforePowerHold);
    attitude_view_set_power_message("Unplug USB to shut down", true);
    now += 1200;
    for (uint32_t elapsed = 0; elapsed <= 1100; elapsed += 20)
        attitude_view_touch_sample(1, now + elapsed, SCREEN_W / 2, SCREEN_H / 2 - UI_S(76));
    attitude_view_touch_sample(0, now + 1120);
    assert(rotateCalls == 1 && powerCalls == 1);
    if (!capture("power-waiting")) return 4;
    puts("Touch callback integration passed, including moving200ms LVGL frames and deferred one-shot release.");
    return 0;
}
