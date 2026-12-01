#pragma once
// SkyGlass-derived CO5300 AMOLED (Arduino_GFX over QSPI) + LVGL.
// Owns the panel + LVGL display driver so main.cpp stays glue-only.
// Includes CST9217 touch; application owns the instrument view.
#include <stdint.h>

namespace display {

// Init the panel and LVGL (draw buffers in PSRAM).
// Returns false if the panel failed to initialize.
bool begin();

// Pump LVGL: render dirty areas + run LVGL timers. Call every loop() iteration.
void loop();

// 0..255 panel brightness (CO5300 command 0x51).
void setBrightness(uint8_t v);

// ms since the last touch (LVGL inactivity timer) — for idle auto-dim.
uint32_t inactiveMs();
// S3: filter raw contacts before LVGL gestures; true consumes the wake touch.
void setTouchFilter(bool (*filter)(bool pressed));
struct TouchDiagnostics {
    uint32_t polls = 0;
    uint32_t readFailures = 0;
    uint32_t maxGapMs = 0;
    uint32_t maxFrameMs = 0;
    uint32_t queueOverflows = 0;
    int lastContacts = 0;
};
// Read on the main/display thread. Counters are cumulative since boot.
TouchDiagnostics touchDiagnostics();
const uint16_t *captureFrame();   // full-screen RGB565 snapshot (SCREEN_W*SCREEN_H), or nullptr

// Rotate the whole UI clockwise by an arbitrary number of degrees (normalized to
// 0..359), e.g. to compensate for any enclosure/mounting angle. Cardinal rotations
// keep their optimized flush paths; other angles use a PSRAM framebuffer. Touch input
// is transformed back into the same logical coordinate space.
void setRotation(uint16_t degrees);
uint16_t rotation();

} // namespace display

uint32_t display_frames();   // total rendered frames (for FPS measurement)
