#include "formats/asura/Sound.hpp"

#include "core/BinaryReader.hpp"

#include <format>

namespace jddvd::asura {

std::vector<SoundName> decodeSNDN(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    const std::uint32_t count = r.u32();
    if (count > payload.size() / 8) throw ParseError(std::format("SNDN: implausible count {}", count));
    std::vector<SoundName> out(count);
    for (auto& s : out) {
        s.id = r.u32();
        s.path = r.cString(4);
    }
    if (r.remaining() != 0) throw ParseError(std::format("SNDN: {} bytes left after {} names", r.remaining(), count));
    return out;
}

std::vector<SoundEmitter> decodePHON(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    const std::uint32_t count = r.u32();
    if (std::uint64_t{count} * 84 != r.remaining())
        throw ParseError(std::format("PHON: {} emitters need {} bytes, chunk has {}", count, std::uint64_t{count} * 84, r.remaining()));
    std::vector<SoundEmitter> out(count);
    for (auto& e : out) {
        e.soundId = r.u32();
        for (auto& f : e.position) f = r.f32();
        e.minDistance = r.f32();
        e.maxDistance = r.f32();
        for (auto& f : e.unknown) f = r.f32();
        for (auto& f : e.volume) f = r.f32();
        for (auto& f : e.pitch) f = r.f32();
        e.unknown2 = r.f32();
        for (auto& f : e.delays) f = r.f32();
        e.uniqueId = r.u32();
    }
    return out;
}

} // namespace jddvd::asura
