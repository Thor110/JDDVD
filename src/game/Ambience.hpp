#pragma once
// Level ambience as the original runs its PHON emitters (0x439B00 loads them,
// 0x427480 runs them every frame; docs/FORMATS.md "Level sounds"). Written
// in our own words from the behaviour; no code is taken from the executable.
//
// An emitter holds a voice only while it is on and the listener is within
// its range. While it holds one and nothing is sounding:
//   * flag bit 0 (repeat) clear: it waits startDelay + intervalMin seconds
//     of in-range time, plays the sound once, and never again;
//   * repeat with intervalMax > 0: the same first wait, then one sound after
//     each random wait in [intervalMin, intervalMax];
//   * repeat with intervalMax = 0: the sound loops.
// Volume and pitch are picked at random in their ranges when the voice is
// taken and before each timed sound.

#include "formats/asura/Sound.hpp"

#include <array>
#include <functional>

namespace jddvd::game {

struct AmbientEmitter {
    asura::SoundEmitter rec;
    bool on = true;      // flag bit 4 at load; ambient switches (ENTI 14) change it
    bool holding = false; // holds a voice (in range and on)
    float timer = 0;     // seconds of in-range wait before the next timed sound
    float volume = 1, pitch = 1;
};

AmbientEmitter makeAmbientEmitter(const asura::SoundEmitter& rec);

// The distance at which the emitter takes a voice: maxDistance, or the
// length of boxOuter with the box fall-off (0x427440).
float ambientRange(const asura::SoundEmitter& e);

// Its gain for a listener at `offset` = listener - emitter (in level-data
// axes): 1 inside minDistance, falling linearly to 0 at maxDistance; with
// the box fall-off, per axis between boxInner and boxOuter, the smallest of
// the three (0x428C90, 0x4280A0).
float ambientGain(const asura::SoundEmitter& e, const std::array<float, 3>& offset);

enum class AmbientAction { None, Release, PlayOnce, PlayLoop };

// One frame. `inRange`: the listener is nearer than ambientRange; `playing`:
// the emitter's voice is still sounding; `roll` gives a number in [0, 1).
AmbientAction stepAmbient(AmbientEmitter& e, bool inRange, bool playing, float dt, const std::function<float()>& roll);

} // namespace jddvd::game
