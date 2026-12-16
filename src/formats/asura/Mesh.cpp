#include "formats/asura/Mesh.hpp"

#include "core/BinaryReader.hpp"

#include <format>
#include <utility>

namespace jddvd::asura {

std::vector<std::array<std::uint16_t, 3>> Mesh::triangles() const {
    std::vector<std::array<std::uint16_t, 3>> out;
    for (std::size_t i = 2; i < indices.size(); ++i) {
        std::uint16_t a = indices[i - 2], b = indices[i - 1], c = indices[i];
        if (a == b || b == c || a == c) continue;
        if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size()) continue;
        if (i % 2) std::swap(a, b); // alternate winding along the strip
        out.push_back({a, b, c});
    }
    return out;
}

Mesh decodeMesh(std::uint32_t id, std::span<const std::byte> data) {
    if (id != kMeshIdSkinned && id != kMeshIdRigid) throw ParseError(std::format("resource id {} is not a mesh", id));
    BinaryReader r(data);
    Mesh m;
    if (id == kMeshIdSkinned) {
        m.kind = Mesh::Kind::Skinned;
        m.name = r.cString(1);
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
            for (auto& f : v.bones) f = r.f32();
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
