#include "formats/asura/Resources.hpp"

#include "core/BinaryReader.hpp"

#include <cstring>
#include <format>
#include <algorithm>
#include <utility>

namespace jddvd::asura {

std::string hexPreview(std::span<const std::byte> data, std::size_t n) {
    std::string out;
    for (std::size_t i = 0; i < std::min(n, data.size()); ++i)
        out += std::format("{}{:02X}", i ? " " : "", std::to_integer<unsigned>(data[i]));
    return out;
}

std::string sniffMagic(std::span<const std::byte> d) {
    auto starts = [&](const char* m) {
        const std::size_t n = std::strlen(m);
        return d.size() >= n && std::memcmp(d.data(), m, n) == 0;
    };
    if (starts("DDS ")) return "DDS";
    if (starts("RIFF")) return d.size() >= 12 && std::memcmp(d.data() + 8, "WAVE", 4) == 0 ? "WAV" : "RIFF";
    if (starts("BIKi") || starts("BIK")) return "BINK";
    if (starts("Asura")) return "ASURA";
    if (starts("OggS")) return "OGG";
    if (starts("\x89PNG")) return "PNG";
    if (starts("BM")) return "BMP?";
    if (d.size() >= 18 && std::to_integer<int>(d[1]) == 0 &&
        (std::to_integer<int>(d[2]) == 2 || std::to_integer<int>(d[2]) == 10) &&
        (std::to_integer<int>(d[16]) == 24 || std::to_integer<int>(d[16]) == 32))
        return "TGA?";
    return {};
}

ResourceParse parseResource(const Chunk& chunk) {
    ResourceParse out;
    try {
        BinaryReader r(chunk.payload);
        Resource res;
        res.type = r.u32();
        res.unknown = r.u32();
        const std::uint32_t size = r.u32();
        res.name = r.cString(4);
        if (res.name.empty()) throw ParseError("empty name");
        for (unsigned char c : res.name)
            if (c < 0x20 || c >= 0x7F) throw ParseError("name contains non-printable bytes");
        if (size > r.remaining())
            throw ParseError(std::format("dataSize {} exceeds remaining {}", size, r.remaining()));
        res.data = r.bytes(size);
        out.resource = std::move(res);
    } catch (const ParseError& e) {
        out.error = e.what();
    }
    return out;
}

} // namespace jddvd::asura
