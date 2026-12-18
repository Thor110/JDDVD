#include "game/Ambience.hpp"

#include <algorithm>
#include <cmath>

namespace jddvd::game {

namespace {

constexpr float kNever = 1e30f; // a played-once emitter's wait

float pick(const std::array<float, 2>& range, float r) { return range[1] > range[0] ? range[0] + (range[1] - range[0]) * r : range[0]; }

void choose(AmbientEmitter& e, const std::function<float()>& roll) {
    e.volume = pick(e.rec.volume, roll());
    e.pitch = pick(e.rec.pitch, roll());
}

} // namespace

AmbientEmitter makeAmbientEmitter(const asura::SoundEmitter& rec) {
    AmbientEmitter e;
    e.rec = rec;
    e.on = (rec.flags & asura::SoundEmitter::kStartsOn) != 0;
    e.timer = rec.startDelay + rec.intervalMin;
    return e;
}

float ambientRange(const asura::SoundEmitter& e) {
    if (e.flags & asura::SoundEmitter::kBox)
        return std::sqrt(e.boxOuter[0] * e.boxOuter[0] + e.boxOuter[1] * e.boxOuter[1] + e.boxOuter[2] * e.boxOuter[2]);
    return e.maxDistance;
}

float ambientGain(const asura::SoundEmitter& e, const std::array<float, 3>& offset) {
    if (e.flags & asura::SoundEmitter::kBox) {
        float g = 1.0f;
        for (std::size_t i = 0; i < 3; ++i) {
            const float d = std::fabs(offset[i]);
            if (d > e.boxOuter[i]) return 0.0f;
            float a = 1.0f;
            if (d >= e.boxInner[i]) a = d < e.boxOuter[i] ? (e.boxOuter[i] - d) / (e.boxOuter[i] - e.boxInner[i]) : 0.0f;
            g = std::min(g, a);
        }
        return g;
    }
    const float d = std::sqrt(offset[0] * offset[0] + offset[1] * offset[1] + offset[2] * offset[2]);
    if (d < e.minDistance) return 1.0f;
    if (d >= e.maxDistance) return 0.0f;
    return (e.maxDistance - d) / (e.maxDistance - e.minDistance);
}

AmbientAction stepAmbient(AmbientEmitter& e, bool inRange, bool playing, float dt, const std::function<float()>& roll) {
    if (!e.holding) {
        if (!e.on || !inRange) return AmbientAction::None;
        e.holding = true;
        choose(e, roll);
        playing = false;
    } else if (!e.on || !inRange) {
        e.holding = false;
        return AmbientAction::Release;
    }
    if (playing) return AmbientAction::None;
    const bool repeat = (e.rec.flags & asura::SoundEmitter::kRepeat) != 0;
    if (repeat && e.rec.intervalMax == 0.0f) return AmbientAction::PlayLoop;
    e.timer -= dt;
    if (e.timer > 0.0f) return AmbientAction::None;
    choose(e, roll);
    e.timer = repeat ? e.rec.intervalMin + (e.rec.intervalMax - e.rec.intervalMin) * roll() : kNever;
    return AmbientAction::PlayOnce;
}

} // namespace jddvd::game
