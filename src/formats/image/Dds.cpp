#include "formats/image/Image.hpp"

#include "core/BinaryReader.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <format>
#include <algorithm>

namespace jddvd::image {
namespace {

constexpr std::uint32_t fourCC(char a, char b, char c, char d) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(a)) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(b)) << 8) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(c)) << 16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(d)) << 24);
}

constexpr std::uint32_t DDPF_ALPHAPIXELS = 0x1, DDPF_FOURCC = 0x4, DDPF_RGB = 0x40,
                        DDPF_LUMINANCE = 0x20000, DDPF_ALPHA = 0x2;

using Rgba = std::array<std::uint8_t, 4>;

Rgba from565(std::uint16_t c) {
    auto r = static_cast<std::uint8_t>((c >> 11) & 0x1F), g = static_cast<std::uint8_t>((c >> 5) & 0x3F),
         b = static_cast<std::uint8_t>(c & 0x1F);
    return {static_cast<std::uint8_t>((r << 3) | (r >> 2)), static_cast<std::uint8_t>((g << 2) | (g >> 4)),
            static_cast<std::uint8_t>((b << 3) | (b >> 2)), 255};
}

std::uint8_t mix(int a, int b, int wa, int wb, int div) { return static_cast<std::uint8_t>((a * wa + b * wb) / div); }

// Decodes one 8-byte DXT colour block into 16 texels. `allowPunchThrough` is
// true only for DXT1, where c0 <= c1 selects 3 colours + transparent.
void colorBlock(const std::byte* p, bool allowPunchThrough, std::array<Rgba, 16>& out) {
    std::uint16_t c0, c1;
    std::uint32_t idx;
    std::memcpy(&c0, p, 2);
    std::memcpy(&c1, p + 2, 2);
    std::memcpy(&idx, p + 4, 4);
    std::array<Rgba, 4> pal{from565(c0), from565(c1), {}, {}};
    if (c0 > c1 || !allowPunchThrough) {
        for (int ch = 0; ch < 3; ++ch) {
            pal[2][ch] = mix(pal[0][ch], pal[1][ch], 2, 1, 3);
            pal[3][ch] = mix(pal[0][ch], pal[1][ch], 1, 2, 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int ch = 0; ch < 3; ++ch) pal[2][ch] = mix(pal[0][ch], pal[1][ch], 1, 1, 2);
        pal[2][3] = 255;
        pal[3] = {0, 0, 0, 0};
    }
    for (int i = 0; i < 16; ++i) out[static_cast<std::size_t>(i)] = pal[(idx >> (2 * i)) & 3];
}

void alphaExplicit(const std::byte* p, std::array<Rgba, 16>& out) {
    std::uint64_t bits;
    std::memcpy(&bits, p, 8);
    for (int i = 0; i < 16; ++i) {
        auto a = static_cast<std::uint8_t>((bits >> (4 * i)) & 0xF);
        out[static_cast<std::size_t>(i)][3] = static_cast<std::uint8_t>(a * 17);
    }
}

void alphaInterpolated(const std::byte* p, std::array<Rgba, 16>& out) {
    const int a0 = std::to_integer<int>(p[0]), a1 = std::to_integer<int>(p[1]);
    std::array<std::uint8_t, 8> pal{static_cast<std::uint8_t>(a0), static_cast<std::uint8_t>(a1)};
    if (a0 > a1) {
        for (int i = 1; i <= 6; ++i) pal[static_cast<std::size_t>(i + 1)] = mix(a0, a1, 7 - i, i, 7);
    } else {
        for (int i = 1; i <= 4; ++i) pal[static_cast<std::size_t>(i + 1)] = mix(a0, a1, 5 - i, i, 5);
        pal[6] = 0;
        pal[7] = 255;
    }
    std::uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<std::uint64_t>(std::to_integer<unsigned>(p[2 + i])) << (8 * i);
    for (int i = 0; i < 16; ++i) out[static_cast<std::size_t>(i)][3] = pal[(bits >> (3 * i)) & 7];
}

std::uint8_t extract(std::uint32_t pixel, std::uint32_t mask, std::uint8_t fallback) {
    if (!mask) return fallback;
    const int shift = std::countr_zero(mask);
    const std::uint32_t maxv = mask >> shift;
    return static_cast<std::uint8_t>(((pixel & mask) >> shift) * 255u / maxv);
}

} // namespace

Image decodeDds(std::span<const std::byte> data) {
    BinaryReader r(data);
    if (r.u32() != fourCC('D', 'D', 'S', ' ')) throw ParseError("not a DDS file");
    if (r.u32() != 124) throw ParseError("DDS: bad header size");
    r.u32(); // flags
    Image img;
    img.height = r.u32();
    img.width = r.u32();
    r.u32(); // pitch / linear size
    r.u32(); // depth
    img.mipLevels = std::max<std::uint32_t>(1, r.u32());
    r.skip(11 * 4);
    r.u32(); // pixel format size
    const std::uint32_t pfFlags = r.u32(), cc = r.u32(), bitCount = r.u32();
    const std::uint32_t rMask = r.u32(), gMask = r.u32(), bMask = r.u32(), aMask = r.u32();
    r.seek(128);

    if (img.width == 0 || img.height == 0 || img.width > 16384 || img.height > 16384)
        throw ParseError("DDS: implausible dimensions");
    img.rgba.assign(std::size_t{img.width} * img.height * 4, 0);

    auto put = [&](std::uint32_t x, std::uint32_t y, const Rgba& c) {
        if (x >= img.width || y >= img.height) return;
        std::memcpy(&img.rgba[(std::size_t{y} * img.width + x) * 4], c.data(), 4);
    };

    if (pfFlags & DDPF_FOURCC) {
        int kind;
        if (cc == fourCC('D', 'X', 'T', '1')) kind = 1;
        else if (cc == fourCC('D', 'X', 'T', '2') || cc == fourCC('D', 'X', 'T', '3')) kind = 3;
        else if (cc == fourCC('D', 'X', 'T', '4') || cc == fourCC('D', 'X', 'T', '5')) kind = 5;
        else throw ParseError(std::format("DDS: unsupported FourCC 0x{:08X}", cc));
        img.sourceFormat = std::format("DXT{}", kind);
        const std::size_t blockBytes = kind == 1 ? 8 : 16;
        std::array<Rgba, 16> texels{};
        for (std::uint32_t by = 0; by < (img.height + 3) / 4; ++by) {
            for (std::uint32_t bx = 0; bx < (img.width + 3) / 4; ++bx) {
                const std::byte* b = r.bytes(blockBytes).data();
                if (kind == 1) {
                    colorBlock(b, true, texels);
                } else {
                    colorBlock(b + 8, false, texels);
                    if (kind == 3) alphaExplicit(b, texels);
                    else alphaInterpolated(b, texels);
                }
                for (std::uint32_t i = 0; i < 16; ++i) put(bx * 4 + i % 4, by * 4 + i / 4, texels[i]);
            }
        }
        return img;
    }

    if (!(pfFlags & (DDPF_RGB | DDPF_LUMINANCE | DDPF_ALPHA)) || bitCount == 0 || bitCount % 8 || bitCount > 32)
        throw ParseError("DDS: unsupported uncompressed pixel format");
    const bool hasAlpha = (pfFlags & (DDPF_ALPHAPIXELS | DDPF_ALPHA)) && aMask;
    img.sourceFormat = std::format("{}bpp {}{}", bitCount, (pfFlags & DDPF_LUMINANCE) ? "L" : "RGB", hasAlpha ? "A" : "");
    const std::size_t bpp = bitCount / 8;
    for (std::uint32_t y = 0; y < img.height; ++y) {
        for (std::uint32_t x = 0; x < img.width; ++x) {
            auto px = r.bytes(bpp);
            std::uint32_t v = 0;
            std::memcpy(&v, px.data(), bpp);
            Rgba c;
            if (pfFlags & DDPF_LUMINANCE) {
                auto l = extract(v, rMask, 0);
                c = {l, l, l, hasAlpha ? extract(v, aMask, 255) : std::uint8_t{255}};
            } else {
                c = {extract(v, rMask, 0), extract(v, gMask, 0), extract(v, bMask, 0),
                     hasAlpha ? extract(v, aMask, 255) : std::uint8_t{255}};
            }
            put(x, y, c);
        }
    }
    return img;
}

Image decodeAuto(std::span<const std::byte> data) {
    if (data.size() >= 4 && std::memcmp(data.data(), "DDS ", 4) == 0) return decodeDds(data);
    return decodeTga(data);
}

} // namespace jddvd::image
