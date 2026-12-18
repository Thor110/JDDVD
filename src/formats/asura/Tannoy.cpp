#include "formats/asura/Tannoy.hpp"

#include <bit>
#include <cstring>

namespace jddvd::asura {

std::optional<TannoyRecord> decodeTannoy(std::span<const std::byte> p) {
    if (p.size() < 12) return std::nullopt;
    auto u32 = [&](std::size_t at) {
        std::uint32_t v = 0;
        std::memcpy(&v, p.data() + at, 4);
        return v;
    };
    if ((u32(4) & 0xFFFF) != kTannoyEntity) return std::nullopt;
    TannoyRecord r;
    r.version = u32(8);
    const std::size_t words = r.version == 4 ? 6 : r.version == 3 || r.version == 2 ? 8 : r.version == 1 ? 4 : r.version == 0 ? 3 : 0;
    if (words == 0 || p.size() < 12 + words * 4) return std::nullopt;
    auto w = [&](std::size_t i) { return u32(12 + i * 4); };
    auto f = [&](std::size_t i) { return std::bit_cast<float>(w(i)); };
    switch (r.version) {
    case 4: {
        r.line = w(0);
        r.a0 = f(1);
        r.a1 = f(2);
        r.b0 = f(3);
        r.b1 = f(4);
        const auto bits = w(5);
        r.aOn = bits & 1;
        r.bOn = bits & 2;
        r.c = bits & 4;
        r.playing = bits & 8;
        break;
    }
    case 3:
    case 2:
        r.line = w(0);
        r.aOn = (w(1) & 0xFF) != 0;
        r.a0 = f(2);
        r.a1 = f(3);
        r.bOn = (w(4) & 0xFF) != 0;
        r.b0 = f(5);
        r.b1 = f(6);
        r.c = (w(7) & 0xFF) != 0;
        r.playing = r.version == 3 && ((w(7) >> 8) & 0xFF) != 0;
        break;
    case 1:
        r.line = w(0);
        r.aOn = (w(1) & 0xFF) != 0;
        r.a0 = f(2);
        r.a1 = f(3);
        break;
    default:
        r.line = 0x150;
        r.aOn = true;
        r.a0 = f(1);
        r.a1 = f(2);
        break;
    }
    return r;
}

} // namespace jddvd::asura
