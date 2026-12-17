#pragma once
// Decoders for individual Asura chunk types.
//
// Every decoder requires the payload to be consumed EXACTLY; anything else
// throws ParseError. `asura-tool report` runs each decoder over every chunk in
// the game, so one report confirms or refutes a layout.
//
// Status (GOG 2.0.0.11; arithmetic checked on report samples, full-data
// validation pending in the next report):
//   TEXT v3  u32 count; count x cstring (padded to 4)        texture names
//   TXFL v1  u32 count; count x u32                          texture flags
//   MTRL v1  u32 count; count x {u32 slot, u32 flags, u32 0} materials
//   HSBB v1  cstring name (pad 4); u32 n; n x {f32 min/max x3 interleaved, u32}
//                                                             per-bone bounds
//   MTRL v0  u32 count; count x {u32 slot, u32 flags}         (32/32 are 12 bytes)
//   FONT v2  char name[100]; f32 lineHeight; u32 pages; char texture[108];
//            u16 firstChar, lastChar; u32 texW, texH; glyphs x {f32 u, v, width}
//            CONFIRMED by exact size on both game fonts (2916 bytes)
//   LTXT v3  u32 count; count x {u32 n (UTF-16 units incl. NUL), n x u16}
//            the game's string table (Misc/English.asr etc.); menus and the HUD
//            refer to strings by index (Dredd.exe 0x438DD0 reads, 0x403680 gets)
//   RSFL v1  u32 count; count x {cstring (pad 4), u32, u32, u32}  (fits 136/140)
//   SKYB v4  f32 r, g, b (0..255); f32 unknown; 6 x cstring (pad 4) cube faces
//            in the order dn, rt, bk, lf, ft, up (by the _dn/_rt/.. suffixes);
//            cstring (pad 4) .bmp name; u32 flag. Sizes fit ar_01 (304) and
//            ar_02 (328); 5 of 38 levels have every string empty (48 bytes).

#include "formats/asura/AsuraArchive.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace jddvd::asura {

struct TextureNames { std::vector<std::string> names; };
struct TextureFlags { std::vector<std::uint32_t> flags; };

struct Material {
    std::uint32_t slot = 0;   // equals the entry index in every sample so far
    std::uint32_t flags = 0;
    std::uint32_t reserved = 0;
};
struct Materials { std::vector<Material> entries; };

struct BoneBounds {
    float minX = 0, maxX = 0, minY = 0, maxY = 0, minZ = 0, maxZ = 0; // stored interleaved min/max
    std::uint32_t flag = 0;
    [[nodiscard]] bool empty() const { return minX > maxX; } // unused bones store +1e30 / -1e30
};
struct HierarchyBounds {
    std::string name;
    std::vector<BoneBounds> bones;
};

struct ResourceListEntry {
    std::string name;
    std::uint32_t a = 0, b = 0, c = 0; // meaning unknown (size? timestamp? flag?)
};
struct ResourceList {
    std::vector<ResourceListEntry> entries;
    std::size_t fillBytes = 0; // trailing 0xDEADBEEF fill (exporter's unused space)
};

struct Glyph { float u = 0, v = 0, width = 0; };
struct Font {
    std::string name;
    float lineHeight = 0;
    std::uint32_t pages = 0;
    std::string texture;           // e.g. "\fonts\x_0.tga"; the RSCF holds it as .dds
    std::uint16_t firstChar = 0, lastChar = 0;
    std::uint32_t textureWidth = 0, textureHeight = 0;
    std::vector<Glyph> glyphs;     // lastChar - firstChar + 1 entries
};

// Localised strings, indexed by the ids the game's code uses. Stored as
// UTF-16 in the file; kept here as UTF-8.
// A level's sky box. Face names are texture paths such as
// "\\environments\\dm_wall\\sky\\demo_b_dn.tga"; empty when the level has none.
struct SkyBox {
    enum Face { Down, Right, Back, Left, Front, Up, FaceCount };
    float colour[3] = {0, 0, 0}; // 0..255, probably the clear/fog colour
    float unknown = 0;           // 0..5.4; maybe a rotation speed
    std::string faces[FaceCount];
    std::string name;            // e.g. "dm_wall_sky.bmp"
    std::uint32_t flag = 0;
    bool empty() const;
};

struct StringTable {
    std::vector<std::string> strings;
    [[nodiscard]] const std::string& get(std::size_t id) const;
};

TextureNames decodeTEXT(const Chunk& c);
StringTable decodeLTXT(const Chunk& c);
Font decodeFONT(const Chunk& c);
TextureFlags decodeTXFL(const Chunk& c);
Materials decodeMTRL(const Chunk& c);
HierarchyBounds decodeHSBB(const Chunk& c);
ResourceList decodeRSFL(const Chunk& c);
SkyBox decodeSKYB(const Chunk& c);

} // namespace jddvd::asura
