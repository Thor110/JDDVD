#include "formats/asura/LevelMesh.hpp"

#include "core/BinaryReader.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace jddvd::asura {

std::vector<LevelObject::Triangle> LevelObject::triangles() const {
    std::vector<Triangle> out;
    for (const auto& p : parts) {
        const std::size_t begin = p.indexStart;
        // indexCount is the part's triangle count (Direct3D's primitive
        // count): its strip uses indexCount + 2 indices.
        const std::size_t end = std::min<std::size_t>(indices.size(), std::size_t{p.indexStart} + p.indexCount + 2);
        const std::uint32_t base = partIndicesRelative ? p.vertexStart : 0;
        for (std::size_t i = begin + 2; i < end; ++i) {
            std::uint32_t a = indices[i - 2] + base, b = indices[i - 1] + base, c = indices[i] + base;
            if (a == b || b == c || a == c) continue;
            if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size()) continue;
            if ((i - begin) % 2) std::swap(a, b);
            out.push_back({{a, b, c}, p.material});
        }
    }
    return out;
}

namespace {

void readObjectData(BinaryReader& r, LevelObject& o, std::size_t objectNumber) {
    std::uint64_t expectVertices = 0, expectIndices = 0;
    for (const auto& p : o.parts) {
        expectVertices = std::max<std::uint64_t>(expectVertices, std::uint64_t{p.vertexStart} + p.vertexCount);
        expectIndices = std::max<std::uint64_t>(expectIndices, std::uint64_t{p.indexStart} + p.indexCount);
    }
    const std::uint32_t vertexCount = r.u32();
    const std::uint32_t indexCount = r.u32();
    if (vertexCount != expectVertices || (indexCount != expectIndices && indexCount != expectIndices + 2))
        throw ParseError(std::format("Env object {}: {} vertices / {} indices, its parts need {} / {} (+2)", objectNumber,
                                     vertexCount, indexCount, expectVertices, expectIndices));
    if (std::uint64_t{vertexCount} * 36 + std::uint64_t{indexCount} * 2 > r.remaining())
        throw ParseError(std::format("Env object {}: data runs past the end", objectNumber));
    o.vertices.resize(vertexCount);
    for (auto& v : o.vertices) {
        for (auto& f : v.pos) f = r.f32();
        for (auto& f : v.normal) f = r.f32();
        v.colour = r.u32();
        for (auto& f : v.uv) f = r.f32();
    }
    o.indices.resize(indexCount);
    for (auto& i : o.indices) i = r.u16();

    bool allAbsolute = true, allRelative = true;
    for (const auto& p : o.parts)
        for (std::uint32_t k = 0; k < p.indexCount; ++k) {
            const std::uint32_t i = o.indices[p.indexStart + k];
            if (i < p.vertexStart || i >= p.vertexStart + p.vertexCount) allAbsolute = false;
            if (i >= p.vertexCount) allRelative = false;
        }
    if (!allAbsolute && !allRelative)
        throw ParseError(std::format("Env object {}: indices fit neither absolute nor relative numbering", objectNumber));
    o.partIndicesRelative = !allAbsolute;
}

} // namespace

LevelMesh decodeLevelMesh(std::span<const std::byte> data) {
    BinaryReader r(data);
    LevelMesh m;
    const std::uint32_t objectCount = r.u32();
    const std::uint32_t partCount = r.u32();
    const std::uint32_t groupCount = r.u32();
    if (std::uint64_t{groupCount} * 12 + std::uint64_t{partCount} * 20 > r.remaining() || objectCount > 100000)
        throw ParseError(std::format("Env: implausible header ({} objects, {} parts, {} groups)", objectCount, partCount, groupCount));
    m.groups.resize(groupCount);
    for (auto& g : m.groups) {
        g.partCount = r.u32();
        g.firstPart = r.u32();
        g.objectIndex = r.u32();
        if (std::uint64_t{g.firstPart} + g.partCount > partCount)
            throw ParseError(std::format("Env: group parts {}+{} exceed {} parts", g.firstPart, g.partCount, partCount));
    }
    std::vector<MeshPart> parts(partCount);
    for (auto& p : parts) {
        p.indexCount = r.u32();
        p.indexStart = r.u32();
        p.material = r.u32();
        p.vertexStart = r.u32();
        p.vertexCount = r.u32();
        if (p.material != kNoMaterial) m.maxMaterial = std::max(m.maxMaterial, p.material);
    }
    m.objects.resize(objectCount);
    for (const auto& g : m.groups) {
        if (g.objectIndex >= objectCount) throw ParseError(std::format("Env: group names object {} of {}", g.objectIndex, objectCount));
        auto& o = m.objects[g.objectIndex];
        o.parts.assign(parts.begin() + g.firstPart, parts.begin() + g.firstPart + g.partCount);
    }
    for (std::size_t i = 0; i < m.objects.size(); ++i) {
        auto& o = m.objects[i];
        readObjectData(r, o, i);
        // An odd index count may be padded to 4 bytes: accept 2 zero bytes
        // when the next object's header does not fit otherwise.
        if (o.indices.size() % 2 && r.remaining() >= 2 && i + 1 < m.objects.size()) {
            const std::size_t at = r.tell();
            const std::uint32_t nextVertices = r.u32();
            r.seek(at);
            std::uint64_t want = 0;
            for (const auto& p : m.objects[i + 1].parts) want = std::max<std::uint64_t>(want, std::uint64_t{p.vertexStart} + p.vertexCount);
            if (nextVertices != want) { r.skip(2); o.paddedIndices = true; }
        }
    }
    if (r.remaining() == 2 && !m.objects.empty() && m.objects.back().indices.size() % 2) {
        r.skip(2);
        m.objects.back().paddedIndices = true;
    }
    if (r.remaining() != 0) throw ParseError(std::format("Env: {} bytes left after {} objects", r.remaining(), objectCount));
    return m;
}

} // namespace jddvd::asura
