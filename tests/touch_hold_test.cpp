#include "../src/touch_hold.h"
#include "../src/touch_samples.h"
#include <assert.h>
#include <stdio.h>

static void held(TouchHold &h, uint32_t start, uint32_t duration, uint32_t cadence = 20) {
    for (uint32_t elapsed = 0; elapsed <= duration; elapsed += cadence)
        h.update(1, start + elapsed);
}

int main() {
    { // Swipes fire once on release and never start leveling.
        TouchHold h;
        h.update(1, 0, 240, 180);
        h.update(1, 200, 150, 186);
        assert(!h.update(1, 1050, 140, 190).armed);
        const auto left = h.update(0, 1100);
        assert(left.faceStep == 1 && !left.trigger);
        assert(h.update(0, 1120).faceStep == 0);
        h.update(1, 1200, 140, 180);
        h.update(1, 1300, 240, 190);
        assert(h.update(0, 1320).faceStep == -1);
        h.update(1, 1400, 140, 180);
        h.update(1, 1500, 240, 280);
        assert(h.update(0, 1520).faceStep == 0);
        h.update(1, 1600, 140, 180);
        h.update(1, 1700, 240, 180);
        h.update(2, 1720);
        assert(h.update(0, 1740).faceStep == 0);
    }
    { // A tap cannot become a hold merely because release is polled late.
        TouchHold h;
        assert(h.update(1, 0).pressed);
        assert(!h.update(0, 200).trigger);
        h.update(1, 1000);
        auto r = h.update(0, 3000);
        assert(r.cancelled && !r.trigger && !r.pressed);
    }
    { // Arm on confirmed DOWN; fire exactly once on release, then rearm.
        TouchHold h;
        for (uint32_t t = 0; t <= 1600; t += 20) {
            const auto r = h.update(1, t);
            assert(r.pressed && !r.trigger);
            assert(r.armed == (t >= 1000));
        }
        assert(h.update(0, 1620).trigger);
        assert(!h.update(0, 1640).trigger);
        assert(!h.update(-1, 1660).trigger);
        held(h, 2000, 1000);
        assert(h.update(0, 3020).trigger);
    }
    { // Motion redraws: healthy200ms and300ms polling must retain progress.
        const uint32_t cadences[] = {200u, 300u};
        for (uint32_t cadence : cadences) {
            TouchHold h;
            for (uint32_t t = 0; t <= 1200; t += cadence) {
                const auto r = h.update(1, t);
                assert(r.pressed && !r.cancelled && !r.trigger);
                assert(r.armed == (t >= 1000));
            }
            assert(h.update(0, 1400).trigger);
            assert(!h.update(0, 1600).trigger);
        }
    }
    { // A450ms frame immediately before valid release does not disarm a hold.
        TouchHold h;
        held(h, 0, 1000);
        assert(h.update(0, 1450).trigger);
    }
    { // Short invalid streak survives even when FIRST fault follows slow frame.
        TouchHold h;
        held(h, 0, 800);
        auto r = h.update(-1, 1100);
        assert(r.pressed && !r.armed && !r.trigger && !r.cancelled);
        r = h.update(-1, 1160);
        assert(r.pressed && !r.armed && !r.trigger);
        assert(h.update(1, 1200).armed);
        assert(h.update(0, 1220).trigger);
    }
    { // Error duration measured from first failure, with bounded ghost press.
        TouchHold h;
        held(h, 0, 1000);
        assert(h.update(-1, 1300).pressed);
        assert(h.update(-1, 1420).pressed);
        auto r = h.update(-1, 1421);
        assert(!r.pressed && !r.trigger && r.cancelled);
        assert(!h.update(1, 2000).pressed);
        assert(!h.update(0, 3000).trigger);
        held(h, 4000, 1000);
        assert(h.update(0, 5020).trigger);
    }
    { // Recovery itself detects prolonged failed-report streak.
        TouchHold h;
        held(h, 0, 1000); h.update(-1, 1020);
        auto r = h.update(0, 1300);
        assert(r.cancelled && !r.trigger && !r.pressed);
    }
    { // Successful reads reset fault streak; isolated faults don't accumulate.
        TouchHold h;
        h.update(1, 0); h.update(-1, 300); h.update(1, 340);
        assert(h.update(-1, 700).pressed);
        assert(h.update(1, 740).pressed);
        assert(h.update(1, 1100).armed);
        assert(h.update(0, 1120).trigger);
    }
    { // Multi-touch cancellation survives transition back to one finger.
        TouchHold h;
        held(h, 0, 1000);
        assert(h.update(2, 1020).cancelled);
        assert(!h.update(1, 1040).pressed);
        assert(!h.update(1, 2300).armed);
        assert(!h.update(0, 2400).trigger);
        held(h, 2500, 1000);
        assert(h.update(0, 3520).trigger);
    }
    {
        TouchHold h;
        h.update(2, 0);
        assert(!h.update(1, 100).pressed);
        assert(!h.update(0, 2000).trigger);
    }
    { // millis wrap for hold and failure streak.
        TouchHold h;
        held(h, 0xFFFFFF00u, 1000);
        assert(h.update(1, 0x00000300u).armed);
        assert(h.update(0, 0x00000320u).trigger);
        TouchHold f;
        f.update(1, 0xFFFFFF00u); f.update(-1, 0xFFFFFFF0u);
        assert(f.update(-1, 0x00000020u).pressed);
        assert(f.update(-1, 0x00000080u).cancelled);
    }
    { // Full gesture unseen: restart on down, never implicitly arm/block forever.
        TouchHold h;
        h.update(1, 0);
        const auto r = h.update(1, 2000);
        assert(r.pressed && !r.armed && !r.cancelled);
        held(h, 2020, 980);
        assert(h.update(0, 3020).trigger);
    }
    { // Even already-armed hold cannot fire after an unseen entire gesture gap.
        TouchHold h;
        held(h, 0, 1000);
        auto r = h.update(0, 2000);
        assert(r.cancelled && !r.trigger);
    }
    { // No new DOWN after threshold: release alone must not arm.
        TouchHold h;
        held(h, 0, 900);
        assert(!h.update(0, 1100).trigger);
    }
    { // Replay200ms frames containing20ms samples in acquisition order. Release
      // during drawing is retained and triggers once AFTER that frame returns.
        TouchSamples<> queue;
        TouchHold h;
        unsigned triggers = 0, delivered = 0;
        for (uint32_t frame = 0; frame < 1600; frame += 200) {
            const unsigned beforeFrame = triggers;
            for (uint32_t t = frame; t < frame + 200; t += 20) {
                const int contacts = t > 1100 ? 0 : (t == 460 ? -1 : 1);
                assert(queue.add({contacts, 42, 73, t}));
            }
            assert(triggers == beforeFrame); // raw queue never invokes callbacks
            TouchSample sample;
            while (queue.next(sample)) {
                assert(sample.timeMs == delivered * 20u);
                assert(sample.x == 42 && sample.y == 73);
                ++delivered;
                if (h.update(sample.contacts, sample.timeMs).trigger) ++triggers;
            }
        }
        assert(triggers == 1 && delivered == 80);
    }
    { // A complete quick tap inside a long draw is replayed as a tap, not lost
      // and not converted into a hold by the replay's later wall clock.
        TouchSamples<> queue;
        TouchHold h;
        queue.add({1, 30, 40, 20});
        queue.add({0, 30, 40, 60});
        TouchSample sample;
        unsigned count = 0;
        while (queue.next(sample)) {
            assert(!h.update(sample.contacts, sample.timeMs).trigger);
            ++count;
        }
        assert(count == 2);
    }
    { // Queue overflow discards ambiguous history and injects cancellation,
      // including when the overflowing frame is a release of an armed hold.
        const int newestSamples[] = {0, 1};
        for (int newest : newestSamples) {
            TouchSamples<4> queue;
            TouchHold h;
            held(h, 0, 1000);
            for (uint32_t t = 1020; t <= 1080; t += 20)
                assert(queue.add({1, 0, 0, t}));
            assert(!queue.add({newest, 0, 0, 1100}));
            queue.add({0, 0, 0, 1120});
            TouchSample sample;
            while (queue.next(sample)) assert(!h.update(sample.contacts, sample.timeMs).trigger);
            held(h, 2000, 1000);
            assert(h.update(0, 3020).trigger);
        }
    }
    { // Queue preserves wraparound timestamps verbatim instead of sorting them.
        TouchSamples<4> queue;
        queue.add({1, 0, 0, 0xFFFFFFF0u});
        queue.add({0, 0, 0, 10u});
        TouchSample sample;
        assert(queue.next(sample) && sample.timeMs == 0xFFFFFFF0u);
        assert(queue.next(sample) && sample.timeMs == 10u);
        assert(!queue.next(sample));
    }
    puts("Touch tests passed: moving-frame queue/replay/overflow, sparse samples, release evidence, read faults, multi-touch, one-shot, wrap.");
}
