#include "formats/asura/Collision.hpp"

#include "core/BinaryReader.hpp"
#include "formats/asura/Resources.hpp"

#include <algorithm>
#include <array>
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
    if (size == 0) return m; // no body (e.g. HSKN v5 'door_button' bone 'obj_root')
    m.unknown = r.u32();
    const std::uint64_t nv = r.u32();
    const std::uint64_t np = r.u32();
    m.field4 = r.u32();
    m.field5 = r.u32();
    const std::uint64_t f4 = m.field4, f5 = m.field5;
    // A u32 of 0xFFFF0000 here is the bounds record's {0, 0xFFFF} pair.
    const bool hasPair = r.remaining() >= 4 && (r.u32() == 0xFFFF0000u);
    r.seek(end - size + 20);
    const std::uint64_t base = 20 + 12 * nv + 8 * np;
    const bool fit0 = base + 32 + 2 * np * (f4 + f5) == size && f4 + f5 <= 16;
    const bool fit1 = base + 28 + 12 * f4 + 2 * np * f5 == size && f5 <= 16;
    const bool fit2 = base + 32 + 12 * f4 + 2 * np * f5 == size && f5 <= 16;
    if (fit0 && hasPair) m.layout = 0;
    else if (fit1 && !hasPair) m.layout = 1;
    else if (fit2 && hasPair) m.layout = 2;
    else if (fit0) m.layout = 0;
    else if (fit1) m.layout = 1;
    else
        throw ParseError(std::format("collision body: size {} fits no layout ({} vertices, {} polygons, fields {} / {}, unknown {}, "
                                     "bounds pair {})",
                                     size, nv, np, m.field4, m.field5, m.unknown, hasPair ? "yes" : "no"));

    CollisionBounds bounds;
    if (m.layout != 1) {
        bounds.a = r.u16();
        bounds.b = r.u16();
    }
    for (auto& f : bounds.minMax) f = r.f32();
    bounds.radius = r.f32();
    m.bounds.push_back(bounds);
    m.vertices.resize(nv);
    for (auto& v : m.vertices) for (auto& f : v) f = r.f32();
    m.polygons.resize(np);
    std::vector<std::uint16_t> polyMaterial;
    for (auto& p : m.polygons) {
        for (auto& i : p) i = r.u16();
        if (m.layout == 1) {
            polyMaterial.push_back(p[3]);
            p[3] = 0xFFFF;
        }
        for (std::size_t k = 0; k < 4; ++k) {
            if (k == 3 && p[3] == 0xFFFF) break;
            if (p[k] >= nv) throw ParseError(std::format("collision body: index {} out of range ({} vertices)", p[k], nv));
        }
    }
    const std::uint64_t arrays = m.layout == 0 ? f4 + f5 : f5;
    if (m.layout != 0) {
        m.normals.resize(f4);
        for (auto& v : m.normals) for (auto& f : v) f = r.f32();
    }
    // The first array is taken as the material (layout 1 has it in the polygons); the rest as "extra".
    if (m.layout == 1) {
        m.materials = std::move(polyMaterial);
        m.extraArrays = static_cast<std::uint32_t>(arrays);
    } else {
        m.materials.resize(arrays ? np : 0);
        for (auto& v : m.materials) v = r.u16();
        m.extraArrays = arrays > 1 ? static_cast<std::uint32_t>(arrays - 1) : 0;
    }
    m.extra.resize(np * m.extraArrays);
    for (auto& v : m.extra) v = r.u16();
    if (r.tell() != end) throw ParseError("collision body: internal size mismatch");
    return m;
}

Emod decodeEMOD(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    Emod e;
    const std::uint32_t count = r.u32();
    if (count > payload.size() / 16) throw ParseError(std::format("EMOD: implausible object count {}", count));
    e.levelName = r.cString(4);
    e.objects.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t start = r.tell();
        EmodObject o;
        try {
            o.name = r.cString(4);
            for (auto& f : o.pivot) f = r.f32();
            for (auto& f : o.fields) f = r.u32();
            o.mesh = readCollisionBody(r);
        } catch (const ParseError& err) {
            const auto from = start >= 32 ? start - 32 : 0;
            throw ParseError(std::format("EMOD object {} of {} ('{}') at 0x{:X}: {}\n      32 bytes before: {}\n      object: {}", i,
                                         count, o.name, start, err.what(), hexPreview(payload.subspan(from, start - from), 32),
                                         hexPreview(payload.subspan(start), 160)));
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
    const std::uint32_t materialArrays = s.fields[2], extraArrays = s.fields[3];
    if (materialArrays > 1 || extraArrays > 1)
        throw ParseError(std::format("SHAP: flags {} / {} not 0 or 1", materialArrays, extraArrays));
    const std::uint64_t tail = (s.fields[0] & 4u) ? 4 : 0;
    const std::uint64_t expect = 28 + 32 + 12ull * vertexCount + 8ull * polyCount + 2ull * polyCount * (materialArrays + extraArrays) + tail + 260;
    if (expect != payload.size())
        throw ParseError(std::format("SHAP: {} vertices / {} polygons / flags {},{},{} need {} bytes, chunk has {}", vertexCount,
                                     polyCount, s.fields[0], materialArrays, extraArrays, expect, payload.size()));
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
    s.mesh.materials.resize(std::size_t{polyCount} * materialArrays);
    for (auto& v : s.mesh.materials) v = r.u16();
    s.mesh.extraArrays = extraArrays;
    s.mesh.extra.resize(std::size_t{polyCount} * extraArrays);
    for (auto& v : s.mesh.extra) v = r.u16();
    s.sourcePath = r.fixedString(260);
    if (tail) s.tail = r.u32(); // after the path: 0x46A4D0 reads it last
    return s;
}

ShapeBreak shapeBreak(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    ShapeBreak b;
    b.meshHash = r.u32();
    const std::uint32_t flags = r.u32();
    r.skip(20); // u32 3, vertex and polygon counts, the two array flags
    r.skip(4);  // the bounds' u16 pair
    for (auto& f : b.bounds) f = r.f32();
    if ((flags & 4u) && payload.size() >= 28 + 32 + 4 + 260) {
        BinaryReader t(payload.subspan(payload.size() - 4, 4)); // the last word
        b.fragKey = t.u32();
    }
    return b;
}

std::uint32_t FragmentSet::replacement() const {
    for (const auto& e : entries)
        if (e.flags & 2u) return e.meshHash;
    return 0;
}

FragmentSet decodeFRAG(std::span<const std::byte> payload) {
    BinaryReader r(payload);
    FragmentSet s;
    s.key = r.u32();
    const std::uint32_t count = r.u32();
    if (8ull + 24ull * count != payload.size())
        throw ParseError(std::format("FRAG: {} entries need {} bytes, chunk has {}", count, 8ull + 24ull * count, payload.size()));
    s.entries.resize(count);
    for (auto& e : s.entries) {
        e.meshHash = r.u32();
        for (auto& f : e.offset) f = r.f32();
        e.flags = r.u32();
        e.pieces = r.u32();
    }
    return s;
}

} // namespace jddvd::asura
