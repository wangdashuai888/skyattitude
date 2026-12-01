#pragma once
#include <stdint.h>
#include <stdlib.h>

// Hardware-independent, release-to-confirm gestures. Negative samples mean an
// unreadable report, NOT release. A long fault or multi-touch cancels the entire
// gesture until an explicit zero-contact report; neither can trigger calibration.
class TouchHold {
public:
    static constexpr uint32_t HoldMs = 1000;
    static constexpr uint32_t ErrorGraceMs = 120;
    struct Result {
        bool pressed = false;
        bool armed = false;
        bool trigger = false;
        bool cancelled = false;
        int faceStep = 0;
        bool moved = false;
        uint32_t heldMs = 0;
    };

    Result update(int contacts, uint32_t now, int x = 0, int y = 0) {
        Result result;
        // Error grace is for failed reads, not rendering/scheduling latency.
        // A healthy sample after a slow frame must not look like an I2C fault.
        if (contacts < 0 && pressed_ && !failing_) {
            failing_ = true;
            failureStart_ = now;
        }
        if (pressed_ && failing_ && uint32_t(now - failureStart_) > ErrorGraceMs) {
            pressed_ = false;
            blocked_ = true;
            result.cancelled = true;
        }
        if (contacts >= 0) {
            failing_ = false;
            if (contacts == 0) {
                // Only confirmed DOWN samples can arm. Time spent waiting for
                // this release cannot upgrade a tap into a completed hold.
                const bool stale = pressed_ && uint32_t(now - lastGood_) >= HoldMs;
                result.trigger = pressed_ && !blocked_ && armed_ && !stale;
                if (pressed_ && !blocked_ && !stale && abs(dx_) >= 60 &&
                    2 * abs(dx_) >= 3 * abs(dy_)) {
                    result.faceStep = dx_ < 0 ? 1 : -1;
                }
                result.cancelled = result.cancelled || stale;
                pressed_ = false;
                blocked_ = false;
                armed_ = false;
            } else if (contacts != 1) {
                result.cancelled = result.cancelled || pressed_;
                pressed_ = false;
                blocked_ = true;
                armed_ = false;
            } else if (!blocked_) {
                // If an entire gesture could have happened without a sample,
                // start fresh. Ordinary healthy 200-300ms frame gaps retain
                // progress, unlike the former unconditional120ms cancellation.
                if (!pressed_ || uint32_t(now - lastGood_) >= HoldMs) {
                    start_ = now;
                    armed_ = false;
                    startX_ = x;
                    startY_ = y;
                    moved_ = false;
                }
                pressed_ = true;
                lastGood_ = now;
                dx_ = x - startX_;
                dy_ = y - startY_;
                moved_ = moved_ || dx_ * dx_ + dy_ * dy_ > 24 * 24;
                armed_ = !moved_ && uint32_t(now - start_) >= HoldMs;
            }
        }
        result.pressed = pressed_;
        result.heldMs = pressed_ ? uint32_t(now - start_) : 0;
        result.armed = pressed_ && armed_;
        result.moved = pressed_ && moved_;
        return result;
    }

private:
    uint32_t start_ = 0, lastGood_ = 0, failureStart_ = 0;
    int startX_ = 0, startY_ = 0, dx_ = 0, dy_ = 0;
    bool moved_ = false;
    bool pressed_ = false, blocked_ = false, armed_ = false, failing_ = false;
};
