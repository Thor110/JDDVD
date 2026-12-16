#pragma once
// Decoded 2D image in tightly packed RGBA8 (byte order R, G, B, A).

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace jddvd::image {

struct Image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
    std::string sourceFormat; // e.g. "DXT1", "A8R8G8B8", "TGA type 2 32bpp"
    std::uint32_t mipLevels = 1;
};

// DirectDraw Surface: DXT1/DXT3/DXT5 and uncompressed RGB(A) via bit masks.
// Only the top mip level is decoded. Throws ParseError.
Image decodeDds(std::span<const std::byte> data);

// Truevision TGA: types 2/3 (raw) and 10/11 (RLE), 8/16/24/32 bpp. Throws ParseError.
Image decodeTga(std::span<const std::byte> data);

// Picks a decoder from magic bytes (DDS) or falls back to TGA.
Image decodeAuto(std::span<const std::byte> data);

// 32bpp top-left-origin uncompressed TGA, for exporting decoded textures.
std::vector<std::byte> encodeTga(const Image& img);

} // namespace jddvd::image
