#include "formats/asura/SpriteAtlas.hpp"

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace jddvd::asura {

SpriteAtlas decodeTTXT(std::span<const std::byte> p) {
    std::size_t at = 0;
    auto need = [&](std::size_t n) {
        if (at + n > p.size()) throw std::runtime_error("TTXT: truncated");
    };
    auto str = [&]() {
        std::string out;
        while (true) {
            need(1);
            const auto c = p[at++];
            if (c == std::byte{0}) break;
            out += static_cast<char>(c);
        }
        at = (at + 3) & ~std::size_t(3);
        return out;
    };
    need(4);
    std::uint32_t count = 0;
    std::memcpy(&count, p.data(), 4);
    at = 4;
    if (count > 4096) throw std::runtime_error("TTXT: implausible count");
    SpriteAtlas a;
    a.texture = str();
    for (std::uint32_t i = 0; i < count; ++i) {
        AtlasSprite s;
        need(24);
        float v[6];
        std::memcpy(v, p.data() + at, 24);
        at += 24;
        s.u0 = v[0]; s.v0 = v[1]; s.u1 = v[2]; s.v1 = v[3]; s.width = v[4]; s.height = v[5];
        s.name = str();
        a.sprites.push_back(std::move(s));
    }
    return a;
}

} // namespace jddvd::asura
