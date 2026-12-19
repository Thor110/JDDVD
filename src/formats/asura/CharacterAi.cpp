#include "formats/asura/CharacterAi.hpp"

#include <bit>
#include <cstring>
#include <utility>

namespace jddvd::asura {

namespace {

std::uint32_t wordAt(std::span<const std::byte> p, std::size_t at) {
    std::uint32_t v = 0;
    if (at + 4 <= p.size()) std::memcpy(&v, p.data() + at, 4);
    return v;
}

// Bytes an order's data takes after its type word, when known.
std::optional<std::size_t> orderSize(std::uint32_t type, std::span<const std::byte> p, std::size_t at) {
    switch (type) {
    case kSayOrder: return wordAt(p, at) == 3 ? std::optional<std::size_t>(7 * 4) : std::nullopt; // writer 0x533230
    case 0x17: return wordAt(p, at) == 1 ? std::optional<std::size_t>(14 * 4) : std::nullopt; // writer 0x5353E0
    default: return std::nullopt;
    }
}

} // namespace

std::optional<CharacterAi> decodeCharacterAi(std::span<const std::byte> p) {
    // The version word: 11 or 12, after a u32 4, followed by 0 or 1, within
    // the record's first 160 bytes (word 19 in every sample).
    std::size_t at = 0;
    for (std::size_t w = 12; w < 40 && at == 0; ++w) {
        const auto v = wordAt(p, w * 4);
        if ((v == 11 || v == 12) && wordAt(p, (w - 1) * 4) == 4 && wordAt(p, (w + 1) * 4) <= 1) at = w * 4;
    }
    if (at == 0 || at + 64 * 4 > p.size()) return std::nullopt;
    CharacterAi ai;
    ai.offset = at;
    ai.version = wordAt(p, at);
    ai.hasLinks = wordAt(p, at + 4);
    for (std::size_t i = 0; i < ai.block.size(); ++i) ai.block[i] = wordAt(p, at + 8 + i * 4);
    std::size_t cur = at + 64 * 4;
    const auto nWords = ai.block[11], nPoints = ai.block[16];
    ai.orderCount = ai.block[59];
    if (nWords > 4096 || nPoints > 4096 || ai.orderCount > 256) return std::nullopt;
    if (cur + nWords * 4 + nPoints * 12 > p.size()) return std::nullopt;
    for (std::uint32_t i = 0; i < nWords; ++i, cur += 4) ai.words.push_back(wordAt(p, cur));
    for (std::uint32_t i = 0; i < nPoints; ++i, cur += 12)
        ai.points.push_back({std::bit_cast<float>(wordAt(p, cur)), std::bit_cast<float>(wordAt(p, cur + 4)), std::bit_cast<float>(wordAt(p, cur + 8))});
    ai.ordersComplete = true;
    for (std::uint32_t i = 0; i < ai.orderCount; ++i) {
        if (cur + 4 > p.size()) { ai.ordersComplete = false; break; }
        AiOrder o;
        o.type = wordAt(p, cur);
        o.offset = cur;
        const auto size = orderSize(o.type, p, cur + 4);
        if (!size || cur + 4 + *size > p.size()) {
            ai.ordersComplete = false;
            ai.stoppedAt = o.type;
            break;
        }
        for (std::size_t k = 0; k < *size; k += 4) o.words.push_back(wordAt(p, cur + 4 + k));
        if (o.type == kSayOrder) {
            o.version = o.words[0];
            o.flags = o.words[1];
            o.target = o.words[2];
            o.a = std::bit_cast<float>(o.words[3]);
            o.b = std::bit_cast<float>(o.words[4]);
            o.c = std::bit_cast<float>(o.words[5]);
            o.line = o.words[6];
        } else {
            o.version = o.words[0];
        }
        cur += 4 + *size;
        ai.orders.push_back(std::move(o));
    }
    ai.rawOffset = cur;
    return ai;
}

} // namespace jddvd::asura
