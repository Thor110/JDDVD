#include "formats/asura/Lights.hpp"

#include "core/BinaryReader.hpp"

#include <cstring>
#include <format>

namespace jddvd::asura {

LevelLights decodeLITE(std::uint32_t version, std::span<const std::byte> payload) {
    if (version < 3) throw ParseError(std::format("LITE v{}: only versions 3 and 4 are known", version));
    BinaryReader r(payload);
    LevelLights out;
    const std::uint32_t count = r.u32();
    for (auto& c : out.colourA) c = r.f32();
    if (version >= 4) {
        for (auto& c : out.colourB) c = r.f32();
        out.flag = r.u32();
    } else {
        out.colourB = out.colourA;
    }
    if (std::uint64_t{count} * 108 != r.remaining())
        throw ParseError(std::format("LITE: {} lights need {} bytes, {} left", count, std::uint64_t{count} * 108, r.remaining()));
    out.lights.resize(count);
    for (auto& l : out.lights) {
        for (auto& w : l.raw) w = r.u32();
        auto f = [&](std::size_t i) { float v; std::memcpy(&v, &l.raw[i], 4); return v; };
        l.position = {f(0), f(1), f(2)};
        l.direction = {f(3), f(4), f(5)};
        l.rgb = {f(6), f(7), f(8)};
        l.intensity = f(9);
        l.radius = f(10);
        l.flags = l.raw[20];
    }
    return out;
}

} // namespace jddvd::asura
