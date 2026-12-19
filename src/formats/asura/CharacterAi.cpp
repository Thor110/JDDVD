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

// Bytes an order's data takes after its type word, from its class's reader
// (vtable slot 3; code in the report's order table). Most readers are a
// bare `ret 4`: those orders carry no data. nullopt for a version whose
// branch is not traced.
std::optional<std::size_t> orderSize(std::uint32_t type, std::span<const std::byte> p, std::size_t at) {
    const auto v = wordAt(p, at);
    using S = std::optional<std::size_t>;
    switch (type) {
    case 1: return 6 * 4;                                      // 0x532980: six words into +0x40
    case kSayOrder:                                            // 0x5332A0
        if (v == 3) return 7 * 4;
        if (v == 2) return 6 * 4;
        return std::nullopt;
    case 10: return v == 0 ? S(11 * 4) : std::nullopt;         // version, ten words
    case kRouteOrder: case kRouteOrderB: {                     // 0x533C50 / 0x5383E0: version, then a header, then points
        if (v != 0) return 4;                                  // other versions read nothing more
        const std::size_t header = type == kRouteOrder ? 5 : 4;
        const auto count = wordAt(p, at + 4 + (type == kRouteOrder ? 4 : 0));
        if (count > 1024) return std::nullopt;
        return 4 + header * 4 + count * 12;
    }
    case 14: return 4;                                         // 0x536000: one word into +0x40
    case 0x17:                                                 // writer 0x5353E0, reader slot 3
        if (v == 1) return 14 * 4;
        if (v == 0) return 10 * 4;
        return std::nullopt;
    case 30: return v == 1 ? S(32 * 4) : std::nullopt;         // version 1: 31 words
    case 31: return v == 0 ? 8 : 4;                            // 0x537530: version, then one word when 0
    case 33:                                                   // 0x538C80
        if (v == 1) return 12;
        if (v == 0) return 8;
        return std::nullopt;
    default: return type <= 0x27 ? S(0) : std::nullopt;        // `ret 4`: no data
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
    ai.startFlags = wordAt(p, at - 8);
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
        } else if ((o.type == kRouteOrder || o.type == kRouteOrderB) && o.words.size() > 1 && o.words[0] == 0) {
            // 11: version 0, w0, count, w2, w3, w4, then count points.
            // 28: version 0, count, w1, w2, w3, then count points.
            const std::size_t header = o.type == kRouteOrder ? 5 : 4;
            const auto count = o.words[o.type == kRouteOrder ? 2 : 1];
            o.version = 0;
            for (std::uint32_t k = 0; k < count; ++k) {
                const std::size_t w = 1 + header + k * 3;
                o.route.push_back({std::bit_cast<float>(o.words[w]), std::bit_cast<float>(o.words[w + 1]), std::bit_cast<float>(o.words[w + 2])});
            }
        } else if (!o.words.empty()) {
            o.version = o.words[0];
        }
        cur += 4 + *size;
        ai.orders.push_back(std::move(o));
    }
    ai.rawOffset = cur;
    return ai;
}

std::optional<CharacterTail> decodeCharacterTail(std::span<const std::byte> p) {
    if (p.size() < 76 + 4 * 18) return std::nullopt;
    const std::size_t end = p.size() - 76;
    // Walk back from the end: the word 6 whose sheet ends three words
    // before the placement.
    for (std::size_t back = 4 * 14; back + 16 <= end; back += 4) {
        const std::size_t at = end - back;
        if (wordAt(p, at) != 6) continue;
        const std::uint32_t n = wordAt(p, at + 40);
        if (n > 16 || at + 44 + 8 * std::size_t{n} != end - 12) continue;
        CharacterTail t;
        for (std::size_t i = 0; i < 4; ++i) t.lists[i] = wordAt(p, at - 16 + 4 * i);
        t.npcClass = wordAt(p, at + 4);
        t.character = wordAt(p, at + 8);
        t.health = std::bit_cast<float>(wordAt(p, at + 24));
        for (std::uint32_t k = 0; k < n; ++k) t.charges.emplace_back(wordAt(p, at + 44 + 8 * k), wordAt(p, at + 48 + 8 * k));
        return t;
    }
    return std::nullopt;
}

} // namespace jddvd::asura
