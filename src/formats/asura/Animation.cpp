#include "formats/asura/Animation.hpp"

#include "core/BinaryReader.hpp"

#include <format>

namespace jddvd::asura {

Animation decodeHCAN(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    Animation a;
    const std::uint32_t bones = r.u32();
    if (bones == 0 || bones > 512) throw ParseError(std::format("HCAN: implausible bone count {}", bones));
    a.duration = r.f32();
    a.blend = r.f32();
    a.turn = r.f32();
    a.rotKeys = r.u32();
    a.posKeys = r.u32();
    a.extraCount = r.u32();
    a.name = r.cString(4);
    if (std::uint64_t{bones} * 16 > r.remaining()) throw ParseError(std::format("HCAN '{}': {} bones do not fit", a.name, bones));
    a.tracks.resize(bones);
    std::uint32_t rotSum = 0, posSum = 0;
    for (std::uint32_t i = 0; i < bones; ++i) {
        auto& t = a.tracks[i];
        t.rotCount = r.u32();
        t.rotStart = r.u32();
        t.posCount = r.u32();
        t.posStart = r.u32();
        if (t.rotStart != rotSum || t.posStart != posSum)
            throw ParseError(std::format("HCAN '{}': bone {} starts at {}/{}, expected {}/{}", a.name, i, t.rotStart, t.posStart, rotSum,
                                         posSum));
        rotSum += t.rotCount;
        posSum += t.posCount;
    }
    if (rotSum != a.rotKeys || posSum != a.posKeys)
        throw ParseError(std::format("HCAN '{}': bones hold {}/{} keys, header says {}/{}", a.name, rotSum, posSum, a.rotKeys, a.posKeys));
    a.dataOffset = r.tell();
    const auto rest = r.bytes(r.remaining());
    a.data.assign(rest.begin(), rest.end());
    return a;
}

} // namespace jddvd::asura
