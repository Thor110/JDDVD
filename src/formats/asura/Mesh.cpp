#include "formats/asura/Mesh.hpp"

#include "core/BinaryReader.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace jddvd::asura {

namespace {

void stripToTriangles(const Mesh& m, std::size_t begin, std::size_t end, std::uint32_t base,
                      std::vector<std::array<std::uint32_t, 3>>& out) {
    for (std::size_t i = begin + 2; i < end; ++i) {
        std::uint32_t a = m.indices[i - 2] + base, b = m.indices[i - 1] + base, c = m.indices[i] + base;
        if (a == b || b == c || a == c) continue;
        if (a >= m.vertices.size() || b >= m.vertices.size() || c >= m.vertices.size()) continue;
        if ((i - begin) % 2) std::swap(a, b); // alternate winding along the strip
        out.push_back({a, b, c});
    }
}

} // namespace

std::vector<std::array<std::uint32_t, 3>> Mesh::triangles() const {
    std::vector<std::array<std::uint32_t, 3>> out;
    if (parts.empty()) {
        stripToTriangles(*this, 0, indices.size(), 0, out);
        return out;
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
        auto t = partTriangles(i);
        out.insert(out.end(), t.begin(), t.end());
    }
    return out;
}

std::vector<std::array<std::uint32_t, 3>> Mesh::partTriangles(std::size_t part) const {
    std::vector<std::array<std::uint32_t, 3>> out;
    if (part >= parts.size()) return out;
    const auto& p = parts[part];
    if (p.indexCount == 0) return out;
    // indexCount is the part's triangle count: its strip has indexCount + 2 indices
    const std::size_t begin = p.indexStart, end = std::min<std::size_t>(indices.size(), std::size_t{p.indexStart} + p.indexCount + 2);
    if (begin < end) stripToTriangles(*this, begin, end, partIndicesRelative ? p.vertexStart : 0, out);
    return out;
}

namespace {

Mesh decodeMultiMesh(BinaryReader& r) {
    Mesh m;
    m.kind = Mesh::Kind::Multi;
    m.name = r.cString(4);
    const std::uint32_t partCount = r.u32();
    const std::uint32_t vertexCount = r.u32();
    const std::uint32_t indexCount = r.u32();
    if (std::uint64_t{partCount} * 20 > r.remaining()) throw ParseError(std::format("implausible part count {}", partCount));
    m.parts.resize(partCount);
    for (auto& p : m.parts) {
        p.indexCount = r.u32();
        p.indexStart = r.u32();
        p.material = r.u32();
        p.vertexStart = r.u32();
        p.vertexCount = r.u32();
        // An empty part (no indices, no vertices) is allowed: the original's
        // draw skips it (0x4726D0). particle_bloke is all empty parts.
        if (p.indexCount == 0 && p.vertexCount == 0) continue;
        if (std::uint64_t{p.indexStart} + p.indexCount + 2 > indexCount || std::uint64_t{p.vertexStart} + p.vertexCount > vertexCount)
            throw ParseError(std::format("part ({} indices at {}, {} vertices at {}) outside {} indices / {} vertices",
                                         p.indexCount, p.indexStart, p.vertexCount, p.vertexStart, indexCount, vertexCount));
    }
    const std::uint64_t need = std::uint64_t{vertexCount} * 32 + std::uint64_t{indexCount} * 2;
    if (need > r.remaining())
        throw ParseError(std::format("needs {} bytes for {} vertices + {} indices, has {}", need, vertexCount, indexCount, r.remaining()));
    m.vertices.resize(vertexCount);
    for (auto& v : m.vertices) {
        for (auto& f : v.pos) f = r.f32();
        for (auto& f : v.normal) f = r.f32();
        for (auto& f : v.uv) f = r.f32();
    }
    m.indices.resize(indexCount);
    for (auto& i : m.indices) i = r.u16();
    m.trailingBytes = r.remaining();

    // Relative or absolute part indices: absolute ones all land inside the
    // part's own vertex range; relative ones stay below its vertex count.
    bool allAbsolute = true, allRelative = true;
    for (const auto& p : m.parts) {
        if (p.indexCount == 0) continue;
        for (std::uint32_t k = 0; k < p.indexCount; ++k) {
            const std::uint32_t i = m.indices[p.indexStart + k];
            if (i < p.vertexStart || i >= p.vertexStart + p.vertexCount) allAbsolute = false;
            if (i >= p.vertexCount) allRelative = false;
        }
    }
    if (!allAbsolute && !allRelative) throw ParseError("part indices fit neither absolute nor relative vertex numbering");
    m.partIndicesRelative = !allAbsolute;
    m.triangleCount = static_cast<std::uint32_t>(m.triangles().size());
    return m;
}

} // namespace

Mesh decodeMesh(std::uint32_t id, std::span<const std::byte> data) {
    if (!isMeshId(id)) throw ParseError(std::format("resource id {} is not a mesh", id));
    BinaryReader r(data);
    Mesh m;
    if (id == kMeshIdMulti) return decodeMultiMesh(r);
    if (id == kMeshIdSkinned) {
        m.kind = Mesh::Kind::Skinned;
        m.name = r.cString(4);
    } else {
        m.kind = Mesh::Kind::Rigid;
        m.nameHash = r.u32();
    }
    m.triangleCount = r.u32();
    const std::uint32_t vertexCount = r.u32();
    const std::uint32_t indexCount = r.u32();
    m.flags = r.u32();

    const std::size_t vertexBytes = id == kMeshIdSkinned ? 64 : 32;
    const std::uint64_t need = std::uint64_t{vertexCount} * vertexBytes + std::uint64_t{indexCount} * 2;
    if (need > r.remaining())
        throw ParseError(std::format("needs {} bytes for {} vertices + {} indices, has {}", need, vertexCount, indexCount, r.remaining()));
    if (indexCount >= 3 && m.triangleCount != indexCount - 2)
        throw ParseError(std::format("triangle count {} does not match strip of {} indices", m.triangleCount, indexCount));

    m.vertices.resize(vertexCount);
    for (auto& v : m.vertices) {
        for (auto& f : v.pos) f = r.f32();
        for (auto& f : v.normal) f = r.f32();
        for (auto& f : v.uv) f = r.f32();
        if (id == kMeshIdSkinned) {
            for (auto& f : v.bones) f = r.f32() / 3.0f; // stored as shader register offsets (Mesh.hpp)
            for (auto& f : v.weights) f = r.f32();
        }
    }
    m.indices.resize(indexCount);
    for (auto& i : m.indices) {
        i = r.u16();
        if (i >= vertexCount) throw ParseError(std::format("index {} out of range ({} vertices)", i, vertexCount));
    }
    m.trailingBytes = r.remaining();
    return m;
}

} // namespace jddvd::asura
