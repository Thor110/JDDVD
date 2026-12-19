#pragma once
// Windows icon files (.ico), for the window icon: the store installs ship
// one beside the game (GOG: goggame-<id>.ico). Each image is a DIB (32, 24
// or 8 bits, with its AND mask) or a PNG (8-bit RGB or RGBA, not
// interlaced). Written from the published file layouts.

#include "formats/image/Image.hpp"

#include <cstddef>
#include <optional>
#include <span>

namespace jddvd::image {

// The largest image the file holds that decodes, or nothing.
[[nodiscard]] std::optional<Image> decodeIco(std::span<const std::byte> data);
// A PNG with 8-bit RGB or RGBA samples (colour types 2 and 6), or nothing.
[[nodiscard]] std::optional<Image> decodePng(std::span<const std::byte> data);

} // namespace jddvd::image
