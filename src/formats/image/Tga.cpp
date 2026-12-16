#include "formats/image/Image.hpp"

#include "core/BinaryReader.hpp"

#include <cstring>
#include <format>
#include <algorithm>

namespace jddvd::image {

Image decodeTga(std::span<const std::byte> data) {
    BinaryReader r(data);
    const auto idLength = r.u8();
    const auto colorMapType = r.u8();
    const auto type = r.u8();
    r.skip(5); // colour map spec
    r.skip(4); // x/y origin
    Image img;
    img.width = r.u16();
    img.height = r.u16();
    const auto bpp = r.u8();
    const auto descriptor = r.u8();
    r.skip(idLength);

    if (colorMapType != 0) throw ParseError("TGA: colour-mapped images are not supported");
    const bool rle = type == 10 || type == 11;
    const bool gray = type == 3 || type == 11;
    if (type != 2 && type != 3 && type != 10 && type != 11) throw ParseError(std::format("TGA: unsupported type {}", type));
    if (gray ? bpp != 8 : (bpp != 16 && bpp != 24 && bpp != 32)) throw ParseError(std::format("TGA: unsupported {} bpp", bpp));
    if (img.width == 0 || img.height == 0) throw ParseError("TGA: empty image");
    img.sourceFormat = std::format("TGA type {} {}bpp", type, bpp);

    const std::size_t pixelBytes = bpp / 8, count = std::size_t{img.width} * img.height;
    img.rgba.resize(count * 4);

    auto decodePixel = [&](const std::byte* p, std::uint8_t* out) {
        auto b = [&](int i) { return std::to_integer<std::uint8_t>(p[i]); };
        if (gray) {
            out[0] = out[1] = out[2] = b(0);
            out[3] = 255;
        } else if (bpp == 16) {
            const std::uint16_t v = static_cast<std::uint16_t>(b(0) | (b(1) << 8));
            auto ex = [](unsigned c) { return static_cast<std::uint8_t>((c << 3) | (c >> 2)); };
            out[0] = ex((v >> 10) & 0x1F);
            out[1] = ex((v >> 5) & 0x1F);
            out[2] = ex(v & 0x1F);
            out[3] = (v & 0x8000) ? 255 : 0;
            if ((descriptor & 0x0F) == 0) out[3] = 255; // no alpha bits declared
        } else {
            out[0] = b(2);
            out[1] = b(1);
            out[2] = b(0);
            out[3] = bpp == 32 ? b(3) : std::uint8_t{255};
        }
    };

    std::size_t i = 0;
    while (i < count) {
        if (!rle) {
            decodePixel(r.bytes(pixelBytes).data(), &img.rgba[i++ * 4]);
            continue;
        }
        const auto header = r.u8();
        const std::size_t run = (header & 0x7F) + 1u;
        if (i + run > count) throw ParseError("TGA: RLE run overflows image");
        if (header & 0x80) {
            std::uint8_t px[4];
            decodePixel(r.bytes(pixelBytes).data(), px);
            for (std::size_t k = 0; k < run; ++k) std::memcpy(&img.rgba[(i + k) * 4], px, 4);
        } else {
            for (std::size_t k = 0; k < run; ++k) decodePixel(r.bytes(pixelBytes).data(), &img.rgba[(i + k) * 4]);
        }
        i += run;
    }

    const bool topLeft = descriptor & 0x20;
    if (!topLeft) { // stored bottom-up: flip to top-down
        const std::size_t row = std::size_t{img.width} * 4;
        for (std::uint32_t y = 0; y < img.height / 2; ++y)
            std::swap_ranges(img.rgba.begin() + static_cast<std::ptrdiff_t>(y * row),
                             img.rgba.begin() + static_cast<std::ptrdiff_t>((y + 1) * row),
                             img.rgba.begin() + static_cast<std::ptrdiff_t>((img.height - 1 - y) * row));
    }
    return img;
}

std::vector<std::byte> encodeTga(const Image& img) {
    std::vector<std::byte> out(18 + img.rgba.size());
    auto set = [&](std::size_t i, unsigned v) { out[i] = static_cast<std::byte>(v & 0xFF); };
    set(2, 2);
    set(12, img.width);
    set(13, img.width >> 8);
    set(14, img.height);
    set(15, img.height >> 8);
    set(16, 32);
    set(17, 0x28); // 8 alpha bits, top-left origin
    for (std::size_t i = 0; i < img.rgba.size(); i += 4) {
        set(18 + i + 0, img.rgba[i + 2]);
        set(18 + i + 1, img.rgba[i + 1]);
        set(18 + i + 2, img.rgba[i + 0]);
        set(18 + i + 3, img.rgba[i + 3]);
    }
    return out;
}

} // namespace jddvd::image
