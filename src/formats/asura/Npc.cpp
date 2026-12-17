#include "formats/asura/Npc.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>

namespace jddvd::asura {

std::vector<NpcTemplate> decodeNPCT(std::uint32_t version, std::span<const std::byte> p) {
    if (version != 2) throw std::runtime_error(std::format("npct: version {} not supported (only 2 is known)", version));
    if (p.size() < 4) throw std::runtime_error("npct: shorter than its count");
    std::uint32_t count = 0;
    std::memcpy(&count, p.data(), 4);
    const std::size_t need = 4 + std::size_t(count) * NpcTemplate::kRecordSize;
    if (p.size() != need) throw std::runtime_error(std::format("npct: {} records need {} bytes, chunk has {}", count, need, p.size()));
    std::vector<NpcTemplate> out(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto* r = p.data() + 4 + std::size_t(i) * NpcTemplate::kRecordSize;
        auto& t = out[i];
        std::memcpy(t.raw.data(), r, NpcTemplate::kRecordSize);
        const auto* name = reinterpret_cast<const char*>(r);
        t.name.assign(name, static_cast<std::size_t>(std::find(name, name + 32, '\0') - name));
        std::memcpy(&t.character, r + 0x20, 4);
        std::memcpy(&t.field24, r + 0x24, 4);
        std::memcpy(&t.field28, r + 0x28, 4);
    }
    return out;
}

} // namespace jddvd::asura
