#include "formats/asura/Objectives.hpp"

#include "core/BinaryReader.hpp"

#include <bit>
#include <cstring>
#include <format>
#include <utility>

namespace jddvd::asura {

namespace {

void readTail(BinaryReader& r, ObjectiveNode& n) {
    const auto ver = r.u32();
    if (ver < 3) return;
    n.state = r.u32();
    n.order = r.u32();
    n.title = r.u32();
    n.description = r.u32();
    if (ver >= 5) n.reward = r.u32();
    const auto flags = r.u32();
    n.latch = flags & 1;
    n.active = flags & 2;
    n.fatal = (flags & 4) && ver != 5;
    if (ver >= 4) {
        n.markerId = r.u32();
        n.markerState = r.u32();
    }
}

void readBase(BinaryReader& r, ObjectiveNode& n) {
    const auto ver = r.u32();
    if (ver > 2) return;
    const auto count = r.u32();
    if (ver == 2) {
        n.d4 = r.u32();
        n.d8 = r.u32();
    }
    if (count > 64) throw ParseError(std::format("objective {}: {} action slots", n.id, count));
    for (std::uint32_t i = 0; i < count; ++i) {
        ObjectiveSlot s;
        s.when = r.u32();
        s.target = r.u32();
        s.action = r.u32();
        s.arg = ver == 0 ? 0 : r.u32();
        if (n.slots.size() < 10) n.slots.push_back(s);
    }
    readTail(r, n);
}

void readCounter(BinaryReader& r, ObjectiveNode& n) {
    const auto ver = r.u32();
    if (ver > 1) return;
    n.counter = true;
    n.target = r.u32();
    n.progress = r.u32();
    if (ver == 1) n.perUnitReward = r.u32();
    readBase(r, n);
}

void readOwn(BinaryReader& r, ObjectiveNode& n, std::size_t words) {
    for (std::size_t i = 0; i < words; ++i) n.own.push_back(r.u32());
}

void readEntries(BinaryReader& r, ObjectiveNode& n, std::uint32_t count) {
    if (count > 64) throw ParseError(std::format("objective {}: {} list entries", n.id, count));
    for (std::uint32_t i = 0; i < count; ++i) {
        ObjectiveEntry e;
        e.entity = r.u32();
        e.status = r.u32();
        n.entries.push_back(e);
    }
}

} // namespace

ObjectiveList decodeObjectives(std::uint32_t version, std::span<const std::byte> payload) {
    BinaryReader r(payload);
    ObjectiveList out;
    out.owner = r.u32();
    out.mode = r.u32();
    const auto count = r.u32();
    if (count > 256) throw ParseError(std::format("objs: {} objectives", count));
    std::uint32_t nextId = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        ObjectiveNode n;
        n.kind = r.u32();
        n.id = out.mode == 1 ? r.u32() : nextId;
        nextId = std::max(nextId, n.id + 1);
        switch (n.kind) {
        case 0: readBase(r, n); break;
        case 2: readOwn(r, n, 4); readCounter(r, n); break;
        case 4:
            readOwn(r, n, 4);
            n.trigger = n.own[1];
            readBase(r, n);
            break;
        case 5: {
            readOwn(r, n, 4);
            readEntries(r, n, n.own[1]);
            readCounter(r, n);
            break;
        }
        case 6: readOwn(r, n, 3); readCounter(r, n); break;
        case 7: {
            readOwn(r, n, 5);
            readEntries(r, n, n.own[1]);
            readCounter(r, n);
            break;
        }
        case 8: readCounter(r, n); break;
        case 9: readOwn(r, n, 3); readCounter(r, n); break;
        default: throw ParseError(std::format("objs: objective {} has kind {}, which is not read", n.id, n.kind));
        }
        out.nodes.push_back(std::move(n));
    }
    if (version > 1 && r.remaining() >= 4) {
        const auto hasNames = r.u32();
        if (hasNames && version > 3) {
            const auto names = r.u32();
            if (names > 256) throw ParseError(std::format("objs: {} names", names));
            for (std::uint32_t i = 0; i < names; ++i) {
                ObjectiveList::Name nm;
                nm.index = r.u32();
                nm.name = r.cString(4);
                nm.description = r.cString(4);
                out.names.push_back(std::move(nm));
            }
        }
    }
    return out;
}

std::optional<MarkerRecord> decodeMarker(std::span<const std::byte> p) {
    if (p.size() < 12) return std::nullopt;
    auto u32 = [&](std::size_t at) {
        std::uint32_t v = 0;
        std::memcpy(&v, p.data() + at, 4);
        return v;
    };
    if ((u32(4) & 0xFFFF) != kMarkerEntity) return std::nullopt;
    MarkerRecord m;
    m.version = u32(8);
    const std::size_t words = m.version == 0 ? 8 : 9;
    if (m.version > 1 || p.size() < 12 + words * 4) return std::nullopt;
    auto f = [&](std::size_t i) { return std::bit_cast<float>(u32(12 + i * 4)); };
    m.position = {f(0), f(1), f(2)};
    m.offset = {f(3), f(4), f(5)};
    m.attach = u32(12 + 6 * 4);
    if (m.version == 1) {
        m.colour = u32(12 + 7 * 4);
        m.flags = u32(12 + 8 * 4);
    } else {
        m.flags = u32(12 + 7 * 4);
    }
    return m;
}

} // namespace jddvd::asura
