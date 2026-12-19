#pragma once
// Lighting a model as the original does (all in the data's space).
//
// Model lights (0x43B5D0): every LITE light with flags bit 2 and a radius,
// at its position, with colour rgb x intensity / 255 x 0.5.
// Per model (0x43C120 → 0x43B880): the lights that reach its position are
// weighed by (1 - distance / radius) x (r + g + b); the strongest few (the
// part drawer asks for 3) are kept.
// Per draw (0x4726D0): each kept light gives a direction (model to light,
// normalised) and a colour (its colour x max(0, 1 - distance / radius)).
// The vertex shader (in the executable as text) then sums, for each light,
// colour x max(0, normal . direction), with no ambient term; the result is
// the vertex colour, clamped to 1. The pixel shader doubles texture x colour
// (as the engine's level vertex colours are drawn).
//
// Not done: spot/box lights (flags bit 5, six more words, a visibility test
// 0x401FE0); dynamic lights from effects (0x43C2F0: muzzle flashes and the
// like).

#include "formats/asura/Lights.hpp"

#include <array>
#include <vector>

namespace jddvd::game {

struct ModelLight {
    std::array<float, 3> position{}, colour{};
    float radius = 0;
};

struct ShadeLight {
    std::array<float, 3> direction{}, colour{};
};

// The lights that light models, from a level's LITE.
[[nodiscard]] std::vector<ModelLight> modelLights(const asura::LevelLights& lite);

// The strongest `most` lights at `at`, as direction and colour.
[[nodiscard]] std::vector<ShadeLight> lightsAt(const std::vector<ModelLight>& lights, const std::array<float, 3>& at, std::size_t most = 3);

// Gloss (the model pixel shader, ps.1.1 in the executable's data):
//   colour = 2 x (vertex light x texture + stage1 x texture alpha x c0).
// The skinned vertex shader's text sets stage 1's coordinates to
// (normal . toEye, (normal . h)^5) with h = (toEye + light 1's direction) x
// c11.w, then has two lines that set both to c11.w; which lines the engine
// keeps, c11.w and c0 are not traced. Ours: the first pair, c11.w = 0.5.
// Stage 1's texture is taken to be \graphics\graphicnovel\specularshader4.dds
// (16 x 16, the only texture so named; inferred).
[[nodiscard]] std::array<float, 2> glossCoords(const std::vector<ShadeLight>& lights, const std::array<float, 3>& normal, const std::array<float, 3>& toEye);

// A vertex's colour from its (unit) normal.
[[nodiscard]] std::array<float, 3> shade(const std::vector<ShadeLight>& lights, const std::array<float, 3>& normal);

} // namespace jddvd::game
