#include "formats/asura/Logic.hpp"

#include <cmath>
#include <cstddef>
#include <cstring>

namespace jddvd::asura {

namespace {

struct Reader {
    std::span<const std::byte> p;
    std::size_t at = 0;
    bool ok = true;
    bool has(std::size_t n) const { return ok && at + n <= p.size(); }
    std::uint32_t u32() {
        if (!has(4)) { ok = false; return 0; }
        std::uint32_t v = 0;
        std::memcpy(&v, p.data() + at, 4);
        at += 4;
        return v;
    }
    std::uint16_t u16() {
        if (!has(2)) { ok = false; return 0; }
        std::uint16_t v = 0;
        std::memcpy(&v, p.data() + at, 2);
        at += 2;
        return v;
    }
    float f32() {
        const auto v = u32();
        float f = 0;
        std::memcpy(&f, &v, 4);
        return f;
    }
};

bool onTriggerBase(std::uint16_t t) {
    return t == logic::kTimer || t == logic::kCounter || t == logic::kVolume || t == logic::kText || t == logic::kFollowerZone;
}

} // namespace

std::optional<LogicRecord> decodeLogic(std::span<const std::byte> payload) {
    if (payload.size() < 12) return std::nullopt;
    Reader r{payload};
    LogicRecord L;
    L.id = r.u32();
    L.type = static_cast<std::uint16_t>(r.u32() & 0xFFFF);
    const auto t = L.type;
    if (!onTriggerBase(t) && t != logic::kRelay && t != logic::kAmbientSwitch) return std::nullopt;
    // Base (0x446AC0).
    const auto baseVersion = r.u32();
    if (baseVersion == 1) r.at -= 4; // old record: nothing read
    else L.enabled = (r.u32() & 1) != 0;
    // Trigger part (0x4482F0).
    if (onTriggerBase(t)) {
        const auto v = r.u32();
        for (std::size_t i = 0; i < 4; ++i) L.lists[i] = r.u16();
        if (v >= 3) L.lists[4] = r.u16();
        if (v > 3) (void)r.u16();
        if (v == 1) L.enabled = (r.u32() & 1) != 0;
    }
    switch (t) {
    case logic::kTimer: {
        const auto v = r.u32();
        L.duration = r.f32();
        L.remaining = v > 0 ? r.f32() : L.duration;
        if (!std::isfinite(L.duration) || !std::isfinite(L.remaining)) return std::nullopt;
        break;
    }
    case logic::kRelay: {
        const auto v = r.u32();
        L.relayFlags = r.u32();
        const auto n = r.u32();
        if (n > 256) return std::nullopt;
        for (std::uint32_t i = 0; i < n && r.ok; ++i) {
            LogicRecord::RelayEntry e;
            e.list = r.u16();
            e.enabled = (r.u16() & 1) != 0; // version < 2 keeps only bit 0; we read only bit 0 always
            e.weight = r.u32();
            L.relay.push_back(e);
        }
        (void)v;
        break;
    }
    case logic::kCounter: {
        const auto v = r.u32();
        L.initial = static_cast<std::int32_t>(r.u32());
        L.current = v > 0 ? static_cast<std::int32_t>(r.u32()) : L.initial;
        break;
    }
    case logic::kAmbientSwitch:
        (void)r.u32();
        L.ambientId = r.u32();
        break;
    case logic::kVolume:
    case logic::kFollowerZone: {
        const auto v = r.u32();
        for (auto& f : L.box) f = r.f32();
        L.who = r.u32();
        L.volumeFlags = r.u32();
        L.volumeEntity = v >= 1 ? r.u32() : 999;
        if (t == logic::kFollowerZone) L.value = r.u32();
        for (float f : L.box)
            if (!std::isfinite(f)) return std::nullopt;
        break;
    }
    case logic::kText: {
        (void)r.u32();
        L.value = r.u32();
        while (r.has(1) && payload[r.at] != std::byte{0}) L.text += static_cast<char>(payload[r.at++]);
        break;
    }
    default: return std::nullopt;
    }
    if (!r.ok) return std::nullopt;
    return L;
}

} // namespace jddvd::asura
