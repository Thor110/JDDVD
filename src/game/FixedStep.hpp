#pragma once
// The clock the game simulation runs on: fixed 1/60 s steps, however fast
// frames are drawn, so movement and the jump come out the same at every
// frame rate. Ours (the original sends its commands every 1/30 s and
// integrates with the frame's time, the frame-rate-dependent jump this
// project set out to fix).
//
// `alpha` is how far the next step has come, 0..1, for drawing between
// steps: the camera is placed between the last two step positions, so the
// view moves smoothly above 60 fps instead of in 60 Hz jumps.

#include <algorithm>

namespace jddvd::game {

struct FixedStep {
    double step = 1.0 / 60.0;
    int maxSteps = 8; // per frame; time beyond that is dropped (slow motion, no spiral)
    double accum = 0;

    // Adds a frame's time; returns how many steps to run now.
    int advance(double frameSeconds) {
        accum += std::max(0.0, frameSeconds);
        int n = static_cast<int>(accum / step);
        if (n > maxSteps) {
            accum -= step * (n - maxSteps);
            n = maxSteps;
        }
        accum -= step * n;
        return n;
    }
    [[nodiscard]] float alpha() const { return static_cast<float>(std::clamp(accum / step, 0.0, 1.0)); }
};

} // namespace jddvd::game
