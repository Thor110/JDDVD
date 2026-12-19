#include "formats/image/Ico.hpp"

#include <zlib.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <utility>
#include <vector>

namespace jddvd::image {

namespace {

std::uint32_t le32(std::span<const std::byte> p, std::size_t at) {
    return static_cast<std::uint32_t>(p[at]) | static_cast<std::uint32_t>(p[at + 1]) << 8 | static_cast<std::uint32_t>(p[at + 2]) << 16 |
           static_cast<std::uint32_t>(p[at + 3]) << 24;
}
std::uint16_t le16(std::span<const std::byte> p, std::size_t at) {
    return static_cast<std::uint16_t>(static_cast<unsigned>(p[at]) | static_cast<unsigned>(p[at + 1]) << 8);
}
std::uint32_t be32(std::span<const std::byte> p, std::size_t at) {
    return static_cast<std::uint32_t>(p[at]) << 24 | static_cast<std::uint32_t>(p[at + 1]) << 16 | static_cast<std::uint32_t>(p[at + 2]) << 8 |
           static_cast<std::uint32_t>(p[at + 3]);
}

std::optional<Image> decodeDib(std::span<const std::byte> p) {
    if (p.size() < 40 || le32(p, 0) < 40) return std::nullopt;
    const std::size_t header = le32(p, 0);
    const auto w = static_cast<std::int32_t>(le32(p, 4));
    const auto h2 = static_cast<std::int32_t>(le32(p, 8));
    const unsigned bpp = le16(p, 14);
    if (w <= 0 || w > 1024 || h2 <= 0 || h2 > 2048 || le32(p, 16) != 0) return std::nullopt;
    const auto width = static_cast<std::uint32_t>(w), height = static_cast<std::uint32_t>(h2 / 2);
    if (height == 0) return std::nullopt;
    std::size_t at = header;
    std::vector<std::uint8_t> palette;
    if (bpp <= 8) {
        std::size_t colours = le32(p, 32);
        if (colours == 0) colours = std::size_t{1} << bpp;
        if (at + colours * 4 > p.size()) return std::nullopt;
        for (std::size_t i = 0; i < colours * 4; ++i) palette.push_back(static_cast<std::uint8_t>(p[at + i]));
        at += colours * 4;
    } else if (bpp != 24 && bpp != 32) return std::nullopt;
    const std::size_t stride = ((width * bpp + 31) / 32) * 4;
    const std::size_t maskStride = ((width + 31) / 32) * 4;
    if (at + stride * height > p.size()) return std::nullopt;
    const bool hasMask = at + stride * height + maskStride * height <= p.size();
    Image img;
    img.width = width;
    img.height = height;
    img.rgba.assign(std::size_t{width} * height * 4, 0);
    img.sourceFormat = "ICO DIB";
    bool anyAlpha = false;
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t row = at + stride * (height - 1 - y); // bottom-up
        for (std::uint32_t x = 0; x < width; ++x) {
            std::uint8_t r = 0, g = 0, b = 0, a = 255;
            if (bpp == 32) {
                b = static_cast<std::uint8_t>(p[row + x * 4]);
                g = static_cast<std::uint8_t>(p[row + x * 4 + 1]);
                r = static_cast<std::uint8_t>(p[row + x * 4 + 2]);
                a = static_cast<std::uint8_t>(p[row + x * 4 + 3]);
                anyAlpha = anyAlpha || a != 0;
            } else if (bpp == 24) {
                b = static_cast<std::uint8_t>(p[row + x * 3]);
                g = static_cast<std::uint8_t>(p[row + x * 3 + 1]);
                r = static_cast<std::uint8_t>(p[row + x * 3 + 2]);
            } else {
                const std::size_t bit = std::size_t{x} * bpp;
                const unsigned byte = static_cast<unsigned>(p[row + bit / 8]);
                const unsigned index = (byte >> (8 - bpp - bit % 8)) & ((1u << bpp) - 1);
                if (index * 4 + 2 < palette.size()) {
                    b = palette[index * 4];
                    g = palette[index * 4 + 1];
                    r = palette[index * 4 + 2];
                }
            }
            auto* o = &img.rgba[(std::size_t{y} * width + x) * 4];
            o[0] = r; o[1] = g; o[2] = b; o[3] = a;
        }
    }
    // The AND mask makes pixels clear where the colour has no alpha.
    if (hasMask && !(bpp == 32 && anyAlpha)) {
        const std::size_t mask = at + stride * height;
        for (std::uint32_t y = 0; y < height; ++y)
            for (std::uint32_t x = 0; x < width; ++x) {
                const unsigned byte = static_cast<unsigned>(p[mask + maskStride * (height - 1 - y) + x / 8]);
                img.rgba[(std::size_t{y} * width + x) * 4 + 3] = ((byte >> (7 - x % 8)) & 1) ? 0 : 255;
            }
    }
    return img;
}

int paeth(int a, int b, int c) {
    const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

} // namespace

std::optional<Image> decodePng(std::span<const std::byte> p) {
    static constexpr unsigned char kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (p.size() < 33 || std::memcmp(p.data(), kSig, 8) != 0) return std::nullopt;
    std::uint32_t width = 0, height = 0;
    unsigned depth = 0, type = 0, interlace = 0;
    std::vector<std::byte> idat;
    for (std::size_t at = 8; at + 12 <= p.size();) {
        const std::size_t len = be32(p, at);
        if (at + 12 + len > p.size()) return std::nullopt;
        const auto tag = p.subspan(at + 4, 4);
        const auto body = p.subspan(at + 8, len);
        if (std::memcmp(tag.data(), "IHDR", 4) == 0 && len >= 13) {
            width = be32(body, 0);
            height = be32(body, 4);
            depth = static_cast<unsigned>(body[8]);
            type = static_cast<unsigned>(body[9]);
            interlace = static_cast<unsigned>(body[12]);
        } else if (std::memcmp(tag.data(), "IDAT", 4) == 0) {
            idat.insert(idat.end(), body.begin(), body.end());
        } else if (std::memcmp(tag.data(), "IEND", 4) == 0) break;
        at += 12 + len;
    }
    if (depth != 8 || (type != 2 && type != 6) || interlace != 0 || width == 0 || height == 0 || width > 4096 || height > 4096) return std::nullopt;
    const std::size_t channels = type == 6 ? 4 : 3, stride = width * channels;
    std::vector<std::uint8_t> raw((stride + 1) * height);
    uLongf outLen = static_cast<uLongf>(raw.size());
    if (uncompress(raw.data(), &outLen, reinterpret_cast<const Bytef*>(idat.data()), static_cast<uLong>(idat.size())) != Z_OK || outLen != raw.size())
        return std::nullopt;
    Image img;
    img.width = width;
    img.height = height;
    img.rgba.resize(std::size_t{width} * height * 4);
    img.sourceFormat = "PNG";
    std::vector<std::uint8_t> prev(stride, 0), cur(stride);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t* line = &raw[y * (stride + 1)];
        const unsigned filter = line[0];
        for (std::size_t i = 0; i < stride; ++i) {
            const int x = line[1 + i], a = i >= channels ? cur[i - channels] : 0, b = prev[i], c = i >= channels ? prev[i - channels] : 0;
            int v = x;
            switch (filter) {
            case 0: break;
            case 1: v = x + a; break;
            case 2: v = x + b; break;
            case 3: v = x + (a + b) / 2; break;
            case 4: v = x + paeth(a, b, c); break;
            default: return std::nullopt;
            }
            cur[i] = static_cast<std::uint8_t>(v & 0xFF);
        }
        for (std::uint32_t x = 0; x < width; ++x) {
            auto* o = &img.rgba[(std::size_t{y} * width + x) * 4];
            o[0] = cur[x * channels];
            o[1] = cur[x * channels + 1];
            o[2] = cur[x * channels + 2];
            o[3] = channels == 4 ? cur[x * channels + 3] : 255;
        }
        prev.swap(cur);
    }
    return img;
}

std::optional<Image> decodeIco(std::span<const std::byte> p) {
    if (p.size() < 6 || le16(p, 0) != 0 || le16(p, 2) != 1) return std::nullopt;
    const std::size_t count = le16(p, 4);
    if (6 + count * 16 > p.size()) return std::nullopt;
    std::optional<Image> best;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t e = 6 + i * 16;
        const std::size_t size = le32(p, e + 8), offset = le32(p, e + 12);
        if (offset >= p.size() || size > p.size() - offset) continue;
        const auto body = p.subspan(offset, size);
        auto img = body.size() >= 8 && static_cast<unsigned>(body[0]) == 0x89 ? decodePng(body) : decodeDib(body);
        if (img && (!best || img->width * img->height > best->width * best->height)) best = std::move(img);
    }
    return best;
}

} // namespace jddvd::image
