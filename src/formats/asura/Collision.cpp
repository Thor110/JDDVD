#include "formats/asura/Collision.hpp"

#include "core/BinaryReader.hpp"

#include <format>
#include <string>
#include <utility>

namespace jddvd::asura {

std::vector<std::array<std::uint32_t, 3>> CollisionMesh::triangles() const {
    std::vector<std::array<std::uint32_t, 3>> out;
    out.reserve(polygons.size() * 2);
    for (const auto& p : polygons) {
        out.push_back({p[0], p[1], p[2]});
        if (p[3] != 0xFFFF) out.push_back({p[0], p[2], p[3]});
    }
    return out;
}

CollisionMesh readCollisionBody(BinaryReader& r) {
    const std::uint32_t size = r.u32();
    if (size > r.remaining()) throw ParseError(std::format("collision body size {} exceeds the {} bytes left", size, r.remaining()));
    const std::size_t end = r.tell() + size;
    CollisionMesh m;
    m.unknown = r.u32();
    const std::uint32_t vertexCount = r.u32();
    const std::uint32_t polyCount = r.u32();
    const std::uint32_t hasExtra = r.u32();
    const std::uint32_t boundsCount = r.u32();
    if (hasExtra > 1) throw ParseError(std::format("collision body: hasExtra is {}", hasExtra));
    const std::uint64_t expect = 20 + 32ull * boundsCount + 12ull * vertexCount + 10ull * polyCount + (hasExtra ? 2ull * polyCount : 0);
    if (expect != size)
        throw ParseError(std::format("collision body: size {} but {} vertices / {} polygons / {} bounds need {}", size, vertexCount, polyCount, boundsCount, expect));

    m.bounds.resize(boundsCount);
    for (auto& b : m.bounds) {
        b.a = r.u16();
        b.b = r.u16();
        for (auto& f : b.minMax) f = r.f32();
        b.radius = r.f32();
    }
    m.vertices.resize(vertexCount);
    for (auto& v : m.vertices) for (auto& f : v) f = r.f32();
    m.polygons.resize(polyCount);
    for (auto& p : m.polygons) {
        for (auto& i : p) i = r.u16();
        for (int k = 0; k < 4; ++k) {
            if (k == 3 && p[3] == 0xFFFF) break;
            if (p[static_cast<std::size_t>(k)] >= vertexCount)
                throw ParseError(std::format("collision body: index {} out of range ({} vertices)", p[static_cast<std::size_t>(k)], vertexCount));
        }
    }
    m.materials.resize(polyCount);
    for (auto& v : m.materials) v = r.u16();
    if (hasExtra) {
        m.extra.resize(polyCount);
        for (auto& v : m.extra) v = r.u16();
    }
    if (r.tell() != end) throw ParseError("collision body: internal size mismatch");
    return m;
}

namespace {

bool printableStringAt(const BinaryReader& r, std::span<const std::byte> data) {
    std::size_t p = r.tell(), n = 0;
    while (p < data.size() && data[p] != std::byte{0}) {
        const auto c = std::to_integer<unsigned>(data[p]);
        if (c < 0x20 || c >= 0x7F) return false;
        ++p;
        ++n;
    }
    return p < data.size() && n >= 2;
}

void readObjectTail(BinaryReader& r, EmodObject& o) {
    for (auto& f : o.pivot) f = r.f32();
    for (auto& f : o.fields) f = r.u32();
    o.mesh = readCollisionBody(r);
}

} // namespace

Emod decodeEMOD(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    Emod e;
    const std::uint32_t count = r.u32();
    if (count > payload.size() / 16) throw ParseError(std::format("EMOD: implausible object count {}", count));
    e.objects.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        EmodObject o;
        o.name = r.cString(4);
        const std::size_t afterName = r.tell();
        try {
            readObjectTail(r, o);
        } catch (const ParseError&) {
            // A second name (seen once, on the first object of ar_01).
            r.seek(afterName);
            if (!printableStringAt(r, payload)) throw;
            o.extraName = r.cString(4);
            readObjectTail(r, o);
        }
        e.objects.push_back(std::move(o));
    }
    if (r.remaining() != 0) throw ParseError(std::format("EMOD: {} bytes left after {} objects", r.remaining(), count));
    return e;
}

Shape decodeSHAP(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    Shape s;
    s.meshHash = r.u32();
    s.fields[0] = r.u32();
    s.fields[1] = r.u32();
    const std::uint32_t vertexCount = r.u32();
    const std::uint32_t polyCount = r.u32();
    s.fields[2] = r.u32();
    s.fields[3] = r.u32();
    const std::uint64_t expect = 28 + 32 + 12ull * vertexCount + 8ull * polyCount + 260;
    if (expect != payload.size())
        throw ParseError(std::format("SHAP: {} vertices / {} polygons need {} bytes, chunk has {}", vertexCount, polyCount, expect, payload.size()));
    CollisionBounds b;
    b.a = r.u16();
    b.b = r.u16();
    for (auto& f : b.minMax) f = r.f32();
    b.radius = r.f32();
    s.mesh.bounds.push_back(b);
    s.mesh.vertices.resize(vertexCount);
    for (auto& v : s.mesh.vertices) for (auto& f : v) f = r.f32();
    s.mesh.polygons.resize(polyCount);
    for (auto& p : s.mesh.polygons) {
        for (auto& i : p) i = r.u16();
        for (std::size_t k = 0; k < 4; ++k)
            if (!(k == 3 && p[3] == 0xFFFF) && p[k] >= vertexCount)
                throw ParseError(std::format("SHAP: index {} out of range ({} vertices)", p[k], vertexCount));
    }
    s.sourcePath = r.fixedString(260);
    return s;
}

} // namespace jddvd::asura
