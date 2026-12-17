#include "formats/asura/Chunks.hpp"

#include "core/BinaryReader.hpp"
#include "formats/asura/Resources.hpp"

#include <format>
#include <utility>

namespace jddvd::asura {
namespace {

void requireTag(const Chunk& c, const char* tag) {
    if (c.tagString() != tag) throw ParseError(std::format("expected {} chunk, got {}", tag, c.tagString()));
}
void requireEnd(const BinaryReader& r, const Chunk& c) {
    if (r.remaining() != 0)
        throw ParseError(std::format("{} v{}: {} trailing bytes after 0x{:X}:\n      {}", c.tagString(), c.version, r.remaining(), r.tell(),
                                     hexPreview(c.payload.subspan(r.tell()), 160)));
}
std::uint32_t boundedCount(BinaryReader& r, std::size_t minEntryBytes) {
    const std::uint32_t n = r.u32();
    if (minEntryBytes && n > r.remaining() / minEntryBytes) throw ParseError(std::format("count {} too large", n));
    return n;
}

} // namespace

TextureNames decodeTEXT(const Chunk& c) {
    requireTag(c, "TEXT");
    BinaryReader r(c.payload);
    TextureNames out;
    const auto n = boundedCount(r, 4);
    for (std::uint32_t i = 0; i < n; ++i) out.names.push_back(r.cString(4));
    requireEnd(r, c);
    return out;
}

Font decodeFONT(const Chunk& c) {
    requireTag(c, "FONT");
    BinaryReader r(c.payload);
    Font f;
    f.name = r.fixedString(100);
    f.lineHeight = r.f32();
    f.pages = r.u32();
    f.texture = r.fixedString(108);
    f.firstChar = r.u16();
    f.lastChar = r.u16();
    f.textureWidth = r.u32();
    f.textureHeight = r.u32();
    if (f.lastChar < f.firstChar) throw ParseError("FONT: lastChar < firstChar");
    for (unsigned ch = f.firstChar; ch <= f.lastChar; ++ch) f.glyphs.push_back({r.f32(), r.f32(), r.f32()});
    requireEnd(r, c);
    return f;
}

TextureFlags decodeTXFL(const Chunk& c) {
    requireTag(c, "TXFL");
    BinaryReader r(c.payload);
    TextureFlags out;
    const auto n = boundedCount(r, 4);
    for (std::uint32_t i = 0; i < n; ++i) out.flags.push_back(r.u32());
    requireEnd(r, c);
    return out;
}

Materials decodeMTRL(const Chunk& c) {
    requireTag(c, "MTRL");
    BinaryReader r(c.payload);
    Materials out;
    const std::size_t entryBytes = c.version == 0 ? 8 : 12;
    const auto n = boundedCount(r, entryBytes);
    for (std::uint32_t i = 0; i < n; ++i) {
        Material m;
        m.slot = r.u32();
        m.flags = r.u32();
        if (entryBytes == 12) m.reserved = r.u32();
        out.entries.push_back(m);
    }
    requireEnd(r, c);
    return out;
}

HierarchyBounds decodeHSBB(const Chunk& c) {
    requireTag(c, "HSBB");
    BinaryReader r(c.payload);
    HierarchyBounds out;
    out.name = r.cString(4);
    const auto n = boundedCount(r, 28);
    for (std::uint32_t i = 0; i < n; ++i) {
        BoneBounds b;
        b.minX = r.f32(); b.maxX = r.f32();
        b.minY = r.f32(); b.maxY = r.f32();
        b.minZ = r.f32(); b.maxZ = r.f32();
        b.flag = r.u32();
        out.bones.push_back(b);
    }
    requireEnd(r, c);
    return out;
}

ResourceList decodeRSFL(const Chunk& c) {
    requireTag(c, "RSFL");
    BinaryReader r(c.payload);
    ResourceList out;
    const auto n = boundedCount(r, 16);
    for (std::uint32_t i = 0; i < n; ++i) {
        ResourceListEntry e;
        e.name = r.cString(4);
        e.a = r.u32();
        e.b = r.u32();
        e.c = r.u32();
        out.entries.push_back(std::move(e));
    }
    // Some lists end in 0xDEADBEEF fill (the exporter's unused space; report 9).
    if (r.remaining() % 4 == 0) {
        BinaryReader probe = r;
        bool fill = true;
        while (fill && probe.remaining() != 0) fill = probe.u32() == 0xDEADBEEFu;
        if (fill) {
            out.fillBytes = r.remaining();
            r = probe;
        }
    }
    requireEnd(r, c);
    return out;
}

} // namespace jddvd::asura
