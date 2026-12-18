#include "formats/asura/Cutscene.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace jddvd::asura {

namespace {

// Bounds-checked reading of one chunk's payload.
class Reader {
public:
    explicit Reader(std::span<const std::byte> p) : p_(p) {}
    std::uint32_t u32() {
        need(4);
        std::uint32_t v = 0;
        std::memcpy(&v, p_.data() + at_, 4);
        at_ += 4;
        return v;
    }
    float f32() {
        const auto v = u32();
        float f = 0;
        std::memcpy(&f, &v, 4);
        return f;
    }
    // NUL-terminated, padded to 4 with at least one NUL.
    std::string str() {
        std::string s;
        for (;;) {
            need(4);
            bool end = false;
            for (std::size_t i = 0; i < 4; ++i) {
                const auto c = static_cast<char>(p_[at_ + i]);
                if (c == '\0') end = true;
                else if (!end) s += c;
            }
            at_ += 4;
            if (end) return s;
            if (s.size() > 512) throw std::runtime_error("cutscene: string too long");
        }
    }
    Vec3 vec3() { return {f32(), f32(), f32()}; }
    [[nodiscard]] std::size_t left() const { return p_.size() - at_; }

private:
    void need(std::size_t n) const {
        if (at_ + n > p_.size()) throw std::runtime_error("cutscene: chunk too short");
    }
    std::span<const std::byte> p_;
    std::size_t at_ = 0;
};

// u32 count, u32 largest index, count x {u32 index, string}.
std::vector<std::string> table(Reader& r) {
    const auto count = r.u32();
    const auto maxIndex = r.u32();
    if (count > 4096 || (count > 0 && maxIndex > 4096)) throw std::runtime_error("cutscene: table too large");
    std::vector<std::string> out(count > 0 ? maxIndex + 1 : 0);
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto index = r.u32();
        auto s = r.str();
        if (index < out.size()) out[index] = std::move(s);
    }
    return out;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

Cutscene readCUTS(const CutsceneChunk& c) {
    Reader r(c.payload);
    const auto v = c.version;
    Cutscene s;
    s.declaredActors = r.u32();
    s.declaredEvents = r.u32();
    if (s.declaredActors > 256 || s.declaredEvents > 4096) throw std::runtime_error("cutscene: counts too large");
    (void)r.vec3(); // not read by playback (an editor position)
    s.name = r.str();
    if (v > 4) (void)r.u32(); // class: 0, the standard cutscene
    if (v > 5) (void)r.u32(); // a byte flag, 0 in the data
    if (v > 1) s.folder = r.str();
    if (v >= 3) s.audio = r.str();
    if (v > 3) s.length = r.f32();
    if (v > 6) {
        s.charNames = table(r);
        s.charPaths = table(r);
        s.animNames = table(r);
        s.animPaths = table(r);
    }
    if (v > 8) {
        s.flags = r.u32() | 4; // the reader always sets the letterbox bit
        (void)r.u32();
    }
    if (v > 9) s.fov = r.f32();
    return s;
}

CutsceneActor readCTAC(const CutsceneChunk& c) {
    Reader r(c.payload);
    CutsceneActor a;
    a.type = r.u32();
    a.declaredTracks = r.u32();
    if (a.declaredTracks > 256) throw std::runtime_error("cutscene: too many tracks");
    a.name = r.str();
    if (c.version > 4) a.objectId = r.u32();
    if (a.type == CutsceneActor::Model) {
        a.charIndex = static_cast<std::int32_t>(r.u32());
        a.animIndex = static_cast<std::int32_t>(r.u32());
        a.animFlags = r.u32();
        a.animParam = r.u32();
        a.attachCount = r.u32();
        (void)r.u32();
    } else if (a.type == CutsceneActor::Prop) {
        a.propHash = r.u32();
    }
    return a;
}

CutsceneTrack readCTTR(const CutsceneChunk& c) {
    Reader r(c.payload);
    const auto v = c.version;
    CutsceneTrack t;
    const auto n = r.u32();
    if (n == 0 || n > 10000) throw std::runtime_error("cutscene: bad key count");
    t.name = r.str();
    for (std::uint32_t i = 0; i < n; ++i) t.positions.push_back(r.vec3());
    for (std::uint32_t i = 0; i < n; ++i) t.times.push_back(v > 1 ? r.f32() : static_cast<float>(i));
    if (v >= 3 && v < 6)
        for (int i = 0; i < 9; ++i) (void)r.f32(); // key 0's rotation as a matrix
    t.keyFlags.assign(n, 0);
    if (v > 3)
        for (auto& f : t.keyFlags) f = r.u32();
    if (c.headerFlags & 1)
        for (std::uint32_t i = 0; i < n; ++i) t.holds.push_back(r.f32());
    if (v > 4) t.flags = r.u32();
    t.rotations.assign(n, Quat{0, 0, 0, 1});
    if (v > 5)
        for (auto& q : t.rotations) q = {r.f32(), r.f32(), r.f32(), r.f32()};
    return t;
}

CutsceneAttachment readCTAT(const CutsceneChunk& c) {
    Reader r(c.payload);
    CutsceneAttachment a;
    a.type = r.u32();
    a.bone = r.str();
    if (c.version >= 1) {
        a.label = r.str();
        a.id = r.u32();
        a.flags = r.u32();
    }
    switch (a.type) {
    case 0: a.value0 = r.u32(); a.value1 = r.u32(); break;
    case 1: case 3: a.value0 = r.u32(); break;
    case 2: a.actor = r.str(); break;
    default: break;
    }
    return a;
}

CutsceneEvent readCTEV(const CutsceneChunk& c) {
    Reader r(c.payload);
    CutsceneEvent e;
    e.type = r.u32();
    e.time = r.f32();
    e.actor = r.str();
    if (c.version > 3) (void)r.u32();
    if (e.type == 0 || e.type == 3) {
        e.animFlags = r.u32();
        e.blend = r.f32();
        e.animIndex = static_cast<std::int32_t>(r.u32());
        if (c.version > 6) { (void)r.u32(); (void)r.u32(); }
        if (e.type == 3) {
            e.speed = r.f32();
            e.duration = r.f32();
        }
    } else if (e.type == 2) {
        e.fovBlend = r.f32();
        e.fovDegrees = r.f32();
    } else if (e.type == 4) {
        e.value = r.u32() & 0xFFFF;
    } else if (e.type == 6 || e.type == 7) {
        e.value = r.u32();
    } else if (e.type == 9) {
        for (auto& v : e.beamFrom) v = r.f32();
        for (auto& v : e.beamTo) v = r.f32();
        e.beamMode = r.u32();
        for (std::size_t i = 0; i < e.beam.size() && r.left() >= 4; ++i) e.beam[i] = r.f32();
    }
    return e;
}

} // namespace

const CutsceneActor* Cutscene::actor(std::string_view n) const {
    const auto want = lower(n);
    for (const auto& a : actors)
        if (lower(a.name) == want) return &a;
    return nullptr;
}

std::vector<Cutscene> decodeCutscenes(std::span<const CutsceneChunk> chunks, std::size_t* errors) {
    std::vector<Cutscene> out;
    std::unordered_set<std::string> names;
    Cutscene* cur = nullptr;
    CutsceneActor* actor = nullptr;
    std::size_t bad = 0;
    for (const auto& c : chunks) {
        try {
            if (c.tag == "CUTS") {
                auto s = readCUTS(c);
                actor = nullptr;
                if (!names.insert(lower(s.name)).second) { cur = nullptr; continue; }
                out.push_back(std::move(s));
                cur = &out.back();
            } else if (!cur) {
                continue;
            } else if (c.tag == "CTAC") {
                if (cur->actors.size() >= cur->declaredActors) { actor = nullptr; continue; }
                cur->actors.push_back(readCTAC(c));
                actor = &cur->actors.back();
            } else if (c.tag == "CTTR") {
                if (actor && actor->tracks.size() < actor->declaredTracks) actor->tracks.push_back(readCTTR(c));
            } else if (c.tag == "CTAT") {
                if (actor) actor->attachments.push_back(readCTAT(c));
            } else if (c.tag == "CTEV") {
                if (cur->events.size() < cur->declaredEvents) cur->events.push_back(readCTEV(c));
            }
        } catch (const std::exception&) {
            ++bad;
        }
    }
    // The tracks of an actor play in order of their first key.
    for (auto& s : out)
        for (auto& a : s.actors)
            std::stable_sort(a.tracks.begin(), a.tracks.end(), [](const CutsceneTrack& x, const CutsceneTrack& y) { return x.times.front() < y.times.front(); });
    if (errors) *errors = bad;
    return out;
}

} // namespace jddvd::asura
