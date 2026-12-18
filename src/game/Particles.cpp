#include "game/Particles.hpp"

#include <algorithm>
#include <cmath>

namespace jddvd::game {

namespace {

void normalise(std::array<float, 3>& v) {
    const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (n > 0)
        for (auto& c : v) c /= n;
}

} // namespace

ParticleEmitter::ParticleEmitter(const asura::ParticleEmitterRecord& record, std::uint32_t seed) : record_(record), rng_(seed ? seed : 1) {
    // 0x421660 refuses a system unless both the rate and the time to emit
    // are above 0 (it is then dead at once).
    valid_ = record_.rate > 0 && record_.lifetime > 0 && record_.templ.lifeRate > 0 && std::isfinite(record_.rate) &&
             std::isfinite(record_.templ.lifeRate);
    // The particle array holds (a whole number from a float) + 1. The float
    // is not in the export; the particles alive at once, rate x the life in
    // seconds, is assumed here (ours: inferred).
    if (valid_) max_ = static_cast<std::size_t>(std::clamp(record_.rate / record_.templ.lifeRate, 0.0f, 4096.0f)) + 1;
    if (record_.startsOn) turnOn();
}

float ParticleEmitter::random() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>((rng_ >> 24) & 0x7F) / 128.0f;
}

void ParticleEmitter::start() {
    emitting_ = valid_;
    accumulator_ = 0;
    interval_ = valid_ ? 1.0f / record_.rate : 1.0f;
    // The proxy's start age (+0xEC) comes off the time to emit once.
    left_ = record_.lifetime - record_.startAge;
    wind_ = record_.windDirection;
    normalise(wind_);
    windSpeed_ = record_.windSpeed;
}

void ParticleEmitter::turnOn() {
    on_ = true;
    if (!emitting_) start();
}

void ParticleEmitter::turnOff() {
    on_ = false;
    emitting_ = false;
}

void ParticleEmitter::spawn(float leftover) {
    const auto& t = record_.templ;
    Particle p;
    p.position = record_.position;
    p.previous = p.position;
    for (int i = 0; i < 3; ++i) p.velocity[i] = record_.direction[i] * record_.speed;
    p.velocity[0] += (random() - 0.5f) * record_.spread;
    p.velocity[2] += (random() - 0.5f) * record_.spread;
    p.velocity[1] -= (random() - 0.5f) * record_.spread;
    p.life = 1;
    p.size = t.startSize;
    p.colour = t.startColour;
    // Moved on by the time since it was due.
    for (int i = 0; i < 3; ++i) p.position[i] += leftover * p.velocity[i];
    if (t.flags & asura::ParticleTemplate::kGravity) p.position[1] += leftover * record_.gravity * leftover * 0.5f;
    p.life -= leftover;
    particles_.push_back(p);
}

void ParticleEmitter::step(float dt) {
    using T = asura::ParticleTemplate;
    const auto& t = record_.templ;
    // The proxy (0x453D40): a system that has finished starts again when
    // the emitter is endless and still on; otherwise the emitter goes off.
    if (on_ && !emitting_ && particles_.empty()) {
        if (record_.endless) start();
        else on_ = false;
    }
    if (emitting_) {
        accumulator_ += dt;
        if (!record_.endless) {
            left_ -= dt;
            if (left_ < 0) emitting_ = false;
        }
        while (accumulator_ > interval_) {
            if (!emitting_ || particles_.size() >= max_) {
                if (particles_.size() >= max_)
                    while (accumulator_ > interval_) accumulator_ -= interval_;
                break;
            }
            if (!record_.byChance || random() < record_.chance) spawn(accumulator_ - interval_);
            if (particles_.size() >= max_)
                while (accumulator_ > interval_) accumulator_ -= interval_;
            else
                accumulator_ -= interval_;
        }
    }
    for (std::size_t i = 0; i < particles_.size();) {
        auto& p = particles_[i];
        p.previous = p.position;
        if (t.flags & T::kGravity) p.velocity[1] += dt * record_.gravity;
        if (record_.wind) {
            const float k = windSpeed_ - (p.velocity[0] * wind_[0] + p.velocity[1] * wind_[1] + p.velocity[2] * wind_[2]);
            if (k > 0)
                for (int a = 0; a < 3; ++a) p.velocity[a] += dt * wind_[a] * k;
        }
        // (Collision, flag 0x40, never applies: an unnamed template loses it.)
        for (int a = 0; a < 3; ++a) p.position[a] += dt * p.velocity[a];
        if (t.flags & T::kDrag)
            for (auto& v : p.velocity) v -= dt * v;
        if (t.flags & T::kColourFades) {
            // 0x4223B0: the first tenth of the life fades in from nothing,
            // then the colour runs from the birth colour to the death one.
            for (int c = 0; c < 4; ++c) {
                const float s = t.startColour[c], e = t.endColour[c];
                p.colour[c] = p.life <= 0.9f ? e + (s - e) * p.life : s * 9.0f * (1.0f - p.life);
                p.colour[c] = std::min(p.colour[c], 1.0f);
            }
        }
        if (t.flags & T::kSizeFades) p.size = t.endSize + (t.startSize - t.endSize) * p.life;
        p.life -= dt * t.lifeRate;
        if (!(p.life > 0)) {
            particles_[i] = particles_.back();
            particles_.pop_back();
        } else {
            ++i;
        }
    }
    if (record_.wind) {
        // Turbulence turns the wind a little in x and z each frame, gusts
        // change its speed, back to the lowest when out of range.
        if (record_.turbulence) {
            wind_[0] += (random() - 0.5f) * 0.05f;
            wind_[2] += (random() - 0.5f) * 0.05f;
            normalise(wind_);
        }
        if (record_.gusts) {
            windSpeed_ += (random() - 0.5f) * 0.05f;
            if (windSpeed_ < record_.windSpeed || windSpeed_ > record_.windSpeedMax) windSpeed_ = record_.windSpeed;
        }
    }
}

} // namespace jddvd::game
