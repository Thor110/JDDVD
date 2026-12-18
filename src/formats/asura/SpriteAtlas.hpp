#pragma once
// TTXT (version 1): a sprite atlas, read by the executable at 0x43A580.
//   u32 count, padded string texture name (NUL, then to a 4-byte boundary)
//   count x {f32 u0, v0, u1, v1 (normalised), f32 width, height (the
//            texture's size in pixels), padded string sprite name}
// A sprite's size on the original's reference screen is (u1 - u0) x width
// by (v1 - v0) x height. The HUD (graphics/HUD/hud.asr, hud2.asr) and the
// menus use them.

#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace jddvd::asura {

struct AtlasSprite {
    std::string name;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    float width = 0, height = 0;
};

struct SpriteAtlas {
    std::string texture;
    std::vector<AtlasSprite> sprites;
};

// Throws std::runtime_error when the payload is too short for its count.
[[nodiscard]] SpriteAtlas decodeTTXT(std::span<const std::byte> payload);

} // namespace jddvd::asura
