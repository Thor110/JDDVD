#pragma once
// Particle emitters (ENTI 0xA) as the original runs them (docs/EFFECTS.md):
// the proxy object 0x453900 turns the system on and off (0x453890), builds
// it from the record (0x453760 -> 0x422300 -> 0x421660) and the system
// spawns, moves and ages its particles each frame (0x421890). Everything
// is in the data's space (y down), as the original keeps it.

#include "formats/asura/Particles.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace jddvd::game {

struct Particle {
    float life = 1;                       // 1 at birth, removed at 0
    std::array<float, 3> position{}, previous{}, velocity{};
    float size = 1;                       // half the quad's side
    std::array<float, 4> colour{1, 1, 1, 1};
};

class ParticleEmitter {
public:
    explicit ParticleEmitter(const asura::ParticleEmitterRecord& record, std::uint32_t seed = 1);

    // Messages 3 and 4 (0x453890): on builds a new system unless one is
    // still emitting; off stops emitting and lets the particles die.
    void turnOn();
    void turnOff();
    void step(float dt);

    [[nodiscard]] bool on() const { return on_; }
    [[nodiscard]] bool emitting() const { return emitting_; }
    [[nodiscard]] const std::vector<Particle>& particles() const { return particles_; }
    [[nodiscard]] const asura::ParticleEmitterRecord& record() const { return record_; }
    [[nodiscard]] std::size_t maxParticles() const { return max_; }
    // 0..1 in 128 steps, as the original's (rand & 0x7F000000) / 2^31.
    float random();

private:
    void start();
    void spawn(float leftover);

    asura::ParticleEmitterRecord record_;
    std::vector<Particle> particles_;
    std::size_t max_ = 0;
    bool on_ = false, emitting_ = false, valid_ = false;
    float accumulator_ = 0, interval_ = 1, left_ = 0;
    std::array<float, 3> wind_{};
    float windSpeed_ = 0;
    std::uint32_t rng_ = 1;
};

} // namespace jddvd::game
