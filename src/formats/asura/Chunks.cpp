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

StoredMessages decodeSMSG(const Chunk& c) {
    requireTag(c, "SMSG");
    BinaryReader r(c.payload);
    StoredMessages out;
    const std::uint32_t lists = boundedCount(r, 1);
    out.flag = r.u32();
    std::vector<std::uint8_t> counts(lists);
    for (auto& n : counts) n = r.u8();
    out.lists.resize(lists);
    for (std::uint32_t i = 0; i < lists; ++i)
        for (std::uint32_t k = 0; k < counts[i]; ++k) {
            StoredMessage m;
            m.id = r.u16();
            const std::uint16_t size = r.u16();
            m.target = r.u32();
            if (size > r.remaining()) throw ParseError(std::format("SMSG message 0x{:X}: payload {} past the end", m.id, size));
            const auto bytes = r.bytes(size);
            m.payload.assign(bytes.begin(), bytes.end());
            out.lists[i].push_back(std::move(m));
        }
    requireEnd(r, c);
    return out;
}

AnimationTable decodeATBL(const Chunk& c) {
    requireTag(c, "ATBL");
    BinaryReader r(c.payload);
    AnimationTable t;
    t.rows = r.u32();
    t.columns = r.u32();
    if (r.remaining() == 0) return t; // a size with no strings
    if (t.rows == 0 || t.columns == 0 || t.rows > 4096 || t.columns > 256 || std::size_t(t.rows) * t.columns * 4 > r.remaining())
        throw ParseError(std::format("ATBL: {} x {} cells do not fit", t.rows, t.columns));
    // A NUL-terminated string padded to a multiple of 4 bytes.
    auto text = [&]() {
        std::string out;
        for (;;) {
            const auto ch = r.u8();
            if (ch == 0) break;
            out.push_back(static_cast<char>(ch));
        }
        const std::size_t used = out.size() + 1;
        for (std::size_t pad = (4 - used % 4) % 4; pad > 0; --pad) (void)r.u8();
        return out;
    };
    t.set = text();
    t.master = text();
    if (t.slave()) t.parent = text();
    t.stance = text();
    t.cells.reserve(std::size_t(t.rows) * t.columns);
    for (std::size_t i = 0; i < std::size_t(t.rows) * t.columns; ++i) {
        auto name = text();
        if (name == "NA") name.clear();
        t.cells.push_back(std::move(name));
    }
    t.trailing = r.remaining();
    return t;
}

TextureNames decodeTEXT(const Chunk& c) {
    requireTag(c, "TEXT");
    BinaryReader r(c.payload);
    TextureNames out;
    const auto n = boundedCount(r, 4);
    for (std::uint32_t i = 0; i < n; ++i) out.names.push_back(r.cString(4));
    requireEnd(r, c);
    return out;
}

bool SkyBox::empty() const {
    for (const auto& f : faces)
        if (!f.empty()) return false;
    return true;
}

SkyBox decodeSKYB(const Chunk& c) {
    requireTag(c, "SKYB");
    BinaryReader r(c.payload);
    SkyBox out;
    for (float& v : out.colour) v = r.f32();
    out.unknown = r.f32();
    for (auto& f : out.faces) f = r.cString(4);
    out.name = r.cString(4);
    out.flag = r.u32();
    requireEnd(r, c);
    return out;
}

namespace {
void appendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) out.push_back(static_cast<char>(cp));
    else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}
} // namespace

const std::string& StringTable::get(std::size_t id) const {
    static const std::string empty;
    return id < strings.size() ? strings[id] : empty;
}

namespace {
// count x {u32 n (UTF-16 units incl. NUL), n x u16}, as LTXT and PTXT store them.
void readUtf16Strings(BinaryReader& r, std::uint32_t n, const char* tag, std::vector<std::string>& out) {
    out.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t len = r.u32();
        if (len > r.remaining() / 2) throw ParseError(std::format("{} string {}: length {} too large", tag, i, len));
        std::string s;
        for (std::uint32_t k = 0; k < len; ++k) {
            char32_t u = r.u16();
            if (u >= 0xD800 && u < 0xDC00 && k + 1 < len) {
                const char32_t lo = r.u16();
                ++k;
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            }
            if (u == 0) {
                // the game overwrites the last unit with NUL; stop at the first one
                for (++k; k < len; ++k) (void)r.u16();
                break;
            }
            appendUtf8(s, u);
        }
        out.push_back(std::move(s));
    }
}

// Chunks are padded to 4 bytes: up to 3 zero bytes may follow.
bool zeroPadding(BinaryReader& r) {
    if (r.remaining() >= 4) return false;
    bool zero = true;
    for (auto b : r.bytes(r.remaining())) zero = zero && b == std::byte{0};
    return zero;
}
} // namespace

StringTable decodeLTXT(const Chunk& c) {
    requireTag(c, "LTXT");
    BinaryReader r(c.payload);
    StringTable out;
    const auto n = boundedCount(r, 4);
    readUtf16Strings(r, n, "LTXT", out.strings);
    if (zeroPadding(r)) return out;
    requireEnd(r, c);
    return out;
}

std::uint32_t textHash(std::string_view name) {
    std::uint32_t h = 0;
    for (char ch : name) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (ch == '\\') ch = '/';
        h = h * 31u + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<signed char>(ch)));
    }
    return h;
}

NamedText decodePTXT(const Chunk& c) {
    requireTag(c, "PTXT");
    BinaryReader r(c.payload);
    NamedText out;
    out.key = r.u32();
    const std::uint32_t n = r.u32();
    if (c.version >= 5) out.language = r.u32();
    if (c.version >= 4) out.name = r.cString(4);
    if (n > r.remaining() / 4) throw ParseError(std::format("PTXT count {} too large", n));
    readUtf16Strings(r, n, "PTXT", out.strings.strings);
    if (zeroPadding(r)) return out;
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
