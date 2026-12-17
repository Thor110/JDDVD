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

namespace {

// u32 0, u32 count, then count records of `words` u32s, exactly.
std::vector<std::uint32_t> countedTable(std::span<const std::byte> data, std::size_t words, const char* what) {
    BinaryReader r(data);
    if (r.u32() != 0) throw ParseError(std::format("{}: first word is not 0", what));
    const std::uint32_t count = r.u32();
    if (std::uint64_t{count} * words * 4 != r.remaining())
        throw ParseError(std::format("{}: {} records of {} bytes do not fill {} bytes", what, count, words * 4, r.remaining()));
    std::vector<std::uint32_t> v(std::size_t{count} * words);
    for (auto& x : v) x = r.u32();
    return v;
}

} // namespace

std::vector<SpeechEntry> decodeSpeechList(std::span<const std::byte> data) {
    const auto v = countedTable(data, 3, "speech list");
    std::vector<SpeechEntry> out(v.size() / 3);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = {v[3 * i], v[3 * i + 1], v[3 * i + 2]};
    return out;
}

std::vector<SoundMapping> decodeSoundMappings(std::span<const std::byte> data) {
    const auto v = countedTable(data, 2, "sound mappings");
    std::vector<SoundMapping> out(v.size() / 2);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = {v[2 * i], v[2 * i + 1]};
    return out;
}

std::vector<float> decodeESFX(std::span<const std::byte> payload) {
    if (payload.size() % 4) throw ParseError(std::format("esfx: {} bytes is not whole floats", payload.size()));
    BinaryReader r(payload);
    std::vector<float> v(payload.size() / 4);
    for (auto& f : v) f = r.f32();
    return v;
}

std::vector<std::uint32_t> decodeMRVB(std::span<const std::byte> payload) {
    if (payload.size() % 4) throw ParseError(std::format("MRVB: {} bytes is not whole words", payload.size()));
    BinaryReader r(payload);
    std::vector<std::uint32_t> v(payload.size() / 4);
    for (auto& w : v) w = r.u32();
    return v;
}

} // namespace jddvd::asura
