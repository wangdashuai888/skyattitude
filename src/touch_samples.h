#pragma once
#include <stdint.h>

// Inspired by capsule-radar's same-thread, between-strip sampling:
// https://github.com/socquique/capsule-radar/commit/57488705adf942483bba3506e70ab3b5d682609d
// This queue retains raw sample validity and time for our release-to-calibrate
// recognizer, then replays OUTSIDE LVGL drawing. No callbacks run during flush.
struct TouchSample {
    int contacts;
    uint16_t x, y;
    uint32_t timeMs;
};

template <unsigned Capacity = 32>
class TouchSamples {
    static_assert(Capacity >= 2, "Need room for cancellation and newest sample");
public:
    // Return false on overflow. Loss of history must cancel, never turn an old
    // down into an apparent long hold. Synthetic multi-touch blocks the gesture
    // until a real release; newest real release, if any, is retained after it.
    bool add(const TouchSample &sample) {
        const bool intact = count_ < Capacity;
        if (!intact) {
            head_ = count_ = 0;
            push({2, 0, 0, sample.timeMs});
        }
        push(sample);
        return intact;
    }
    bool next(TouchSample &sample) {
        if (!count_) return false;
        sample = samples_[head_];
        head_ = (head_ + 1) % Capacity;
        --count_;
        return true;
    }
private:
    void push(const TouchSample &sample) {
        samples_[(head_ + count_) % Capacity] = sample;
        ++count_;
    }
    TouchSample samples_[Capacity] = {};
    unsigned head_ = 0, count_ = 0;
};
