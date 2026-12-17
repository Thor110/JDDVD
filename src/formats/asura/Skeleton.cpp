#include "formats/asura/Skeleton.hpp"

#include "core/BinaryReader.hpp"
#include "formats/asura/Resources.hpp"

#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace jddvd::asura {

namespace {

// Reads boneCount x {name, [body]} and requires the payload to end exactly
// (after bodies, a 24-byte trailer is also accepted).
void readTail(BinaryReader r, std::vector<Bone>& bones, bool bodies, std::vector<float>& trailer) {
    for (auto& b : bones) {
        b.name = r.cString(4);
        if (bodies) b.shape = readCollisionBody(r);
        else b.shape.reset();
    }
    trailer.clear();
    if (bodies && r.remaining() == 24)
        while (r.remaining() != 0) trailer.push_back(r.f32());
    if (r.remaining() != 0) throw ParseError(std::format("{} bytes left after the last bone", r.remaining()));
}

} // namespace

Skeleton decodeHSKN(std::uint32_t version, std::span<const std::byte> payload) {
    if (version < 2 || version > 5) throw ParseError(std::format("HSKN v{} is not decoded yet", version));
    BinaryReader r(payload);
    Skeleton s;
    const std::uint32_t skinCount = r.u32();
    const std::uint32_t count = r.u32();
    if (count == 0 || count > 512 || skinCount > payload.size() / 72)
        throw ParseError(std::format("HSKN: unexpected header {} / {} bones", skinCount, count));
    s.name = r.cString(4);
    if (skinCount != 0) {
        const bool wide = version <= 3;
        s.skinRecordSize = wide ? 160 : 72;
        const std::size_t boneAt = wide ? 96 : 48, weightAt = wide ? 128 : 56;
        if (std::uint64_t{skinCount} * s.skinRecordSize > r.remaining())
            throw ParseError(std::format("HSKN: {} skin records of {} bytes exceed the {} bytes left", skinCount, s.skinRecordSize,
                                         r.remaining()));
        s.skin.resize(skinCount);
        for (std::uint32_t i = 0; i < skinCount; ++i) {
            const std::size_t at = r.tell();
            auto& k = s.skin[i];
            for (auto& v : k.vec) v = r.f32();
            r.seek(at + boneAt);
            for (auto& v : k.bone) v = wide ? r.u32() : r.u16();
            r.seek(at + weightAt);
            for (auto& v : k.weight) v = r.f32();
            r.seek(at + s.skinRecordSize);
            float sum = 0;
            bool ok = true;
            for (std::size_t j = 0; j < 4; ++j) {
                if (k.weight[j] < 0) continue;
                sum += k.weight[j];
                if (k.bone[j] >= count) ok = false;
            }
            if (!ok || !(std::fabs(sum - 1.0f) <= 0.01f))
                throw ParseError(std::format("HSKN: skin record {} of {} ({} bytes) at 0x{:X} does not fit (bones {} {} {} {}, weight sum {})\n      {}",
                                             i, skinCount, s.skinRecordSize, at, k.bone[0], k.bone[1], k.bone[2], k.bone[3], sum,
                                             hexPreview(payload.subspan(at), 2 * s.skinRecordSize > 192 ? 192 : 2 * s.skinRecordSize)));
        }
    }
    const std::size_t skeletonAt = r.tell();
    s.bones.resize(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto& b = s.bones[i];
        b.parent = r.u32();
        if (b.parent >= count || (i > 0 && b.parent >= i && b.parent != 0))
            throw ParseError(std::format("HSKN: bone {} has parent {} (skeleton at 0x{:X}, {} skin records)\n      {}", i, b.parent,
                                         skeletonAt, skinCount, hexPreview(payload.subspan(skeletonAt), 96)));
    }
    for (auto& b : s.bones) {
        for (auto& f : b.pos) f = r.f32();
        for (auto& f : b.rot) f = r.f32();
    }
    // v3/v5 normally carry bodies, v2/v4 normally not; try the usual one first.
    const bool first = version == 3 || version == 5;
    const std::size_t tailAt = r.tell();
    std::string errors;
    for (const bool bodies : {first, !first}) {
        try {
            readTail(r, s.bones, bodies, s.trailer);
            s.bodies = bodies;
            return s;
        } catch (const ParseError& e) {
            errors += std::format("\n      as names{}: {}", bodies ? " + bodies" : " only", e.what());
        }
    }
    throw ParseError(std::format("HSKN v{} '{}': {} bones, {} skin records; bone names at 0x{:X} ({} bytes left) fit no layout{}\n      {}",
                                 version, s.name, count, skinCount, tailAt, payload.size() - tailAt, errors,
                                 hexPreview(payload.subspan(tailAt), 128)));
}

} // namespace jddvd::asura
