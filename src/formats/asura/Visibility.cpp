#include "formats/asura/Visibility.hpp"

#include "core/BinaryReader.hpp"

#include <format>

namespace jddvd::asura {

std::vector<std::vector<std::uint32_t>> decodeMLIN(std::uint32_t version, std::span<const std::byte> payload) {
    if (version != 1) throw ParseError(std::format("MLIN: version {} (the loader reads 1)", version));
    BinaryReader r(payload);
    const std::uint32_t count = r.u32();
    if (std::uint64_t{count} * 4 > r.remaining()) throw ParseError(std::format("MLIN: {} objects do not fit {} bytes", count, r.remaining()));
    std::vector<std::vector<std::uint32_t>> lists(count);
    for (auto& l : lists) {
        const std::uint32_t n = r.u32();
        if (std::uint64_t{n} * 4 > r.remaining()) throw ParseError(std::format("MLIN: a list of {} does not fit {} bytes", n, r.remaining()));
        l.resize(n);
        for (auto& i : l) i = r.u32();
    }
    if (r.remaining() != 0) throw ParseError(std::format("MLIN: {} bytes left over", r.remaining()));
    return lists;
}

} // namespace jddvd::asura
