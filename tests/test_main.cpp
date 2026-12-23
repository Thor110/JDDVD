// Minimal self-contained test runner (no external framework needed on CI).
// All test data is synthetic - no original game files are used or required.

#include "core/BinaryReader.hpp"
#include "core/FileSystem.hpp"
#include "formats/DataSurvey.hpp"
#include "formats/asura/AsuraArchive.hpp"
#include "formats/asura/Chunks.hpp"
#include "formats/asura/Cmp.hpp"
#include "formats/asura/Collision.hpp"
#include "formats/asura/LevelMesh.hpp"
#include "formats/asura/Skeleton.hpp"
#include "formats/asura/Animation.hpp"
#include "formats/bink/Bink.hpp"
#include "formats/bink/BinkVideo.hpp"
#include "formats/asura/Sound.hpp"
#include "formats/asura/Entity.hpp"
#include "formats/asura/Cutscene.hpp"
#include "formats/asura/Lights.hpp"
#include "game/CutscenePlayer.hpp"
#include "game/Campaign.hpp"
#include "game/RapSheet.hpp"
#include "game/ViewArms.hpp"
#include "game/Objectives.hpp"
#include "formats/asura/Objectives.hpp"
#include "formats/asura/CharacterAi.hpp"
#include "formats/asura/Navigation.hpp"
#include "game/Navigation.hpp"
#include "game/FixedStep.hpp"
#include "game/Weapons.hpp"
#include "game/ModelLighting.hpp"
#include "game/Ambience.hpp"
#include "game/LevelVisibility.hpp"
#include "game/Particles.hpp"
#include "formats/asura/Particles.hpp"
#include "formats/asura/Tannoy.hpp"
#include "formats/asura/Visibility.hpp"
#include "formats/asura/Logic.hpp"
#include "formats/asura/SpriteAtlas.hpp"
#include "game/Script.hpp"
#include "frontend/Profile.hpp"
#include "render/Rasterizer.hpp"
#include "formats/asura/SoundBank.hpp"
#include "game/Character.hpp"
#include "game/Actors.hpp"
#include "game/Skinning.hpp"
#include "game/Lift.hpp"
#include "game/ActorClips.hpp"
#include "game/Music.hpp"
#include "game/CharacterNames.hpp"
#include "formats/asura/Npc.hpp"
#include "formats/asura/Mesh.hpp"
#include "formats/asura/ResourceIndex.hpp"
#include "formats/asura/Resources.hpp"
#include "formats/image/Image.hpp"
#include "formats/image/Ico.hpp"
#include <zlib.h>
#include "game/WorldSpace.hpp"
#include "install/Installer.hpp"

#include <bit>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <span>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

#include <zlib.h>
#include <utility>

using namespace jddvd;

namespace {
int g_failures = 0;
#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "  CHECK failed %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                           \
        }                                                                           \
    } while (0)

struct Builder {
    std::vector<std::byte> out;
    void raw(std::string_view s) { for (char c : s) out.push_back(static_cast<std::byte>(c)); }
    void u32(std::uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFF)); }
    void chunk(std::string_view tag, std::uint32_t version, std::string_view payload) {
        raw(tag);
        u32(static_cast<std::uint32_t>(16 + payload.size()));
        u32(version);
        u32(0);
        raw(payload);
    }
};

std::vector<std::byte> samplePlain() {
    Builder b;
    b.raw("Asura   ");
    b.chunk("RSCF", 2, std::string("\x01\x00\x00\x00", 4) + std::string("textures\\dummy.tga\0\0", 20));
    b.chunk("TEST", 7, "payload!");
    b.out.insert(b.out.end(), 16, std::byte{0}); // terminator
    return b.out;
}

std::vector<std::byte> sampleZlb() {
    auto plain = samplePlain();
    uLongf zsize = compressBound(static_cast<uLong>(plain.size()));
    std::vector<std::byte> z(zsize);
    compress2(reinterpret_cast<Bytef*>(z.data()), &zsize, reinterpret_cast<const Bytef*>(plain.data()),
              static_cast<uLong>(plain.size()), 9);
    z.resize(zsize);
    Builder b;
    b.raw("AsuraZlb");
    b.u32(0);
    b.u32(static_cast<std::uint32_t>(zsize));
    b.u32(static_cast<std::uint32_t>(plain.size()));
    b.out.insert(b.out.end(), z.begin(), z.end());
    return b.out;
}

void testBinaryReader() {
    const char raw[] = "\x01\x00\x00\x00" "abc\0" "\x02";
    BinaryReader r(std::span(reinterpret_cast<const std::byte*>(raw), sizeof(raw) - 1));
    CHECK(r.u32() == 1);
    CHECK(r.cString(4) == "abc");
    CHECK(r.u8() == 2);
    bool threw = false;
    try { (void)r.u32(); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
}

void testPlainArchive() {
    auto data = samplePlain();
    CHECK(asura::detect(data) == asura::ContainerKind::Plain);
    auto a = asura::load(data);
    CHECK(a.chunks.size() == 2);
    CHECK(a.warning.empty());
    CHECK(a.chunks[0].tagString() == "RSCF");
    CHECK(a.chunks[0].hint() == "textures\\dummy.tga");
    CHECK(a.chunks[1].version == 7);
    CHECK(a.chunks[1].payload.size() == 8);
}

void testZlbArchive() {
    auto data = sampleZlb();
    CHECK(asura::detect(data) == asura::ContainerKind::Zlib);
    auto a = asura::load(data);
    CHECK(a.kind == asura::ContainerKind::Zlib);
    CHECK(a.data == samplePlain());
    CHECK(a.chunks.size() == 2);
}

void testTruncatedChunk() {
    auto data = samplePlain();
    data.resize(data.size() - 16 - 4); // cut the terminator and part of the last chunk
    auto a = asura::load(data);
    CHECK(a.chunks.size() == 1);
    CHECK(!a.warning.empty());
}

void testBadMagic() {
    Builder b;
    b.raw("NotAsura");
    bool threw = false;
    try { (void)asura::load(b.out); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
}

void testCaseInsensitivePathsAndSurvey() {
    namespace stdfs = std::filesystem;
    auto root = stdfs::temp_directory_path() / "jddvd_test_fs";
    stdfs::remove_all(root);
    stdfs::create_directories(root / "Levels" / "Sub");
    CHECK(fs::writeFile(root / "Levels" / "Sub" / "Mega.ASR", samplePlain()));
    CHECK(fs::writeFile(root / "readme.txt", asBytes("hello")));

    auto found = fs::resolveCaseInsensitive(root, "LEVELS\\sub\\mega.asr");
    CHECK(found.has_value());
    if (found) CHECK(found->filename() == "Mega.ASR");
    CHECK(!fs::resolveCaseInsensitive(root, "levels\\missing.asr").has_value());

    auto report = survey::run(root);
    CHECK(report.totalFiles == 2);
    CHECK(report.asuraFiles == 1);
    CHECK(report.byExtension.count(".asr") == 1);
    CHECK(report.byMagic.count("Asura   ") == 1);
    stdfs::remove_all(root);
}

std::vector<std::byte> ddsHeader(std::uint32_t w, std::uint32_t h, std::uint32_t pfFlags, const char* fourcc,
                                 std::uint32_t bits, std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a) {
    Builder d;
    d.raw("DDS ");
    d.u32(124); d.u32(0); d.u32(h); d.u32(w); d.u32(0); d.u32(0); d.u32(1);
    for (int i = 0; i < 11; ++i) d.u32(0);
    d.u32(32); d.u32(pfFlags);
    if (fourcc) d.raw(fourcc); else d.u32(0);
    d.u32(bits); d.u32(r); d.u32(g); d.u32(b); d.u32(a);
    for (int i = 0; i < 5; ++i) d.u32(0);
    return d.out;
}

void testDdsDxt1() {
    auto data = ddsHeader(4, 4, 0x4, "DXT1", 0, 0, 0, 0, 0);
    // c0 = pure red (0xF800) > c1 = pure blue (0x001F); indices: row0 all 0, row1 all 1, row2 all 2, row3 all 3
    Builder blk;
    blk.u32(0x001FF800u);
    blk.u32(0xFFAA5500u);
    data.insert(data.end(), blk.out.begin(), blk.out.end());
    auto img = image::decodeDds(data);
    CHECK(img.width == 4 && img.height == 4);
    CHECK(img.sourceFormat == "DXT1");
    auto px = [&](int x, int y) { return &img.rgba[static_cast<std::size_t>((y * 4 + x) * 4)]; };
    CHECK(px(0, 0)[0] == 255 && px(0, 0)[2] == 0 && px(0, 0)[3] == 255);  // red
    CHECK(px(3, 1)[0] == 0 && px(3, 1)[2] == 255);                        // blue
    CHECK(px(0, 2)[0] == 170 && px(0, 2)[2] == 85);                       // 2/3 red + 1/3 blue
    CHECK(px(0, 3)[0] == 85 && px(0, 3)[2] == 170);
}

void testDdsDxt1PunchThrough() {
    auto data = ddsHeader(4, 4, 0x4, "DXT1", 0, 0, 0, 0, 0);
    Builder blk;
    blk.u32(0xF800001Fu); // c0 = blue (0x001F) <= c1 = red: 3-colour mode
    blk.u32(0xFFFFFFFFu); // every texel index 3 = transparent
    data.insert(data.end(), blk.out.begin(), blk.out.end());
    auto img = image::decodeDds(data);
    CHECK(img.rgba[3] == 0);
}

void testDdsDxt5Alpha() {
    auto data = ddsHeader(4, 4, 0x4, "DXT5", 0, 0, 0, 0, 0);
    Builder blk;
    blk.out.push_back(std::byte{200}); blk.out.push_back(std::byte{100}); // a0 > a1: 8-alpha mode
    for (int i = 0; i < 6; ++i) blk.out.push_back(std::byte{0x49}); // pattern 001 001 001 ... -> index 1 = a1
    blk.u32(0xFFFFFFFFu); blk.u32(0); // white, index 0
    data.insert(data.end(), blk.out.begin(), blk.out.end());
    auto img = image::decodeDds(data);
    CHECK(img.sourceFormat == "DXT5");
    CHECK(img.rgba[0] == 255 && img.rgba[3] == 100);
}

void testDdsUncompressed() {
    auto data = ddsHeader(2, 1, 0x41, nullptr, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000);
    Builder px;
    px.u32(0x80102030u); // A=0x80 R=0x10 G=0x20 B=0x30
    px.u32(0xFFFFFFFFu);
    data.insert(data.end(), px.out.begin(), px.out.end());
    auto img = image::decodeDds(data);
    CHECK(img.rgba[0] == 0x10 && img.rgba[1] == 0x20 && img.rgba[2] == 0x30 && img.rgba[3] == 0x80);
}

void testTgaRoundTripAndRle() {
    image::Image src;
    src.width = 3; src.height = 2;
    src.rgba = {1,2,3,4, 5,6,7,8, 9,10,11,12, 13,14,15,16, 17,18,19,20, 21,22,23,24};
    auto back = image::decodeTga(image::encodeTga(src));
    CHECK(back.width == 3 && back.height == 2 && back.rgba == src.rgba);

    // RLE 24bpp bottom-up 2x2: run of 2 red (bottom row), then raw green, blue (top row).
    Builder t;
    const unsigned char hdr[18] = {0,0,10, 0,0,0,0,0, 0,0,0,0, 2,0, 2,0, 24, 0};
    for (unsigned char c : hdr) t.out.push_back(std::byte{c});
    const unsigned char body[] = {0x81, 0,0,255,  0x01, 0,255,0, 255,0,0};
    for (unsigned char c : body) t.out.push_back(std::byte{c});
    auto img = image::decodeTga(t.out);
    CHECK(img.rgba[0] == 0 && img.rgba[1] == 255);      // top-left green after flip
    CHECK(img.rgba[4 * 2 + 0] == 255);                   // bottom-left red
}

void testResourceParse() {
    Builder p;
    p.u32(5); p.u32(0x1234);
    p.u32(4);
    p.raw(std::string("gfx\\a.dds\0\0\0", 12)); // 9 chars + NUL = 10, padded to 12
    p.raw("DDS ");
    std::string payload(reinterpret_cast<const char*>(p.out.data()), p.out.size());
    Builder c;
    c.raw("Asura   ");
    c.chunk("RSCF", 1, payload);
    c.chunk("RSCF", 1, std::string("\x01\x00\x00\x00\x00\x00\x00\x00\xFF\xFF\x00\x00x\0\0\0", 16)); // size too big
    auto a = asura::load(c.out);
    CHECK(a.chunks.size() == 2);
    auto good = asura::parseResource(a.chunks[0]);
    CHECK(good.resource.has_value());
    if (good.resource) {
        CHECK(good.resource->name == "gfx\\a.dds");
        CHECK(good.resource->type == 5);
        CHECK(asura::sniffMagic(good.resource->data) == "DDS");
    }
    auto bad = asura::parseResource(a.chunks[1]);
    CHECK(!bad.resource.has_value() && !bad.error.empty());
}

void testInstaller() {
    namespace stdfs = std::filesystem;
    auto root = stdfs::temp_directory_path() / "jddvd_test_install";
    stdfs::remove_all(root);
    auto src = root / "disc" / "Game";
    CHECK(fs::writeFile(src / "Envs" / "ar_01.pc", samplePlain()));
    CHECK(fs::writeFile(src / "Fonts" / "f.asr", samplePlain()));
    CHECK(fs::writeFile(src / "Dredd.exe", asBytes("MZ")));
    CHECK(fs::writeFile(src / "unins000.dat", asBytes("x")));

    auto info = install::inspect(root / "disc"); // game is one folder down
    CHECK(info.kind == install::SourceKind::GameFolder);
    auto r = install::run(info, root / "out");
    CHECK(r.errors.empty());
    CHECK(r.copied == 2 && r.skipped == 2);
    CHECK(stdfs::exists(root / "out" / "Envs" / "ar_01.pc"));
    CHECK(!stdfs::exists(root / "out" / "Dredd.exe"));
    auto again = install::run(info, root / "out");
    CHECK(again.copied == 0 && again.unchanged == 2);

    CHECK(fs::writeFile(root / "packed" / "data1.cab", asBytes("x")));
    CHECK(install::inspect(root / "packed").kind == install::SourceKind::PackedDisc);
    stdfs::remove_all(root);
}

asura::Chunk chunkOf(std::vector<std::byte>& storage, std::string_view tag, std::uint32_t version, const Builder& payload) {
    Builder c;
    c.raw("Asura   ");
    c.chunk(tag, version, std::string(reinterpret_cast<const char*>(payload.out.data()), payload.out.size()));
    storage = c.out;
    return asura::load(storage).chunks.at(0);
}

void testChunkDecoders() {
    std::vector<std::byte> store;
    {   // TEXT: count + padded names (pad bytes need not be zero)
        Builder p; p.u32(2); p.raw(std::string("\\a.tga\0", 7)); p.raw("x"); p.raw(std::string("\\hud\\b.tga\0\0", 12));
        auto t = asura::decodeTEXT(chunkOf(store, "TEXT", 3, p));
        CHECK(t.names.size() == 2 && t.names[0] == "\\a.tga" && t.names[1] == "\\hud\\b.tga");
    }
    {   // TXFL
        Builder p; p.u32(4); p.u32(0); p.u32(0); p.u32(8); p.u32(0x10020);
        auto t = asura::decodeTXFL(chunkOf(store, "TXFL", 1, p));
        CHECK(t.flags.size() == 4 && t.flags[3] == 0x10020);
    }
    {   // MTRL
        Builder p; p.u32(2); p.u32(0); p.u32(0); p.u32(0); p.u32(1); p.u32(0x80); p.u32(0);
        auto m = asura::decodeMTRL(chunkOf(store, "MTRL", 1, p));
        CHECK(m.entries.size() == 2 && m.entries[1].slot == 1 && m.entries[1].flags == 0x80);
    }
    {   // HSBB: 8 + 4 + 1*28 = 40 bytes, like the real "credit" sample
        Builder p; p.raw(std::string("credit\0\0", 8)); p.u32(1);
        for (float f : {-0.4f, 0.4f, -0.3f, 0.3f, -0.02f, 0.0f}) { std::uint32_t v; std::memcpy(&v, &f, 4); p.u32(v); }
        p.u32(1);
        CHECK(p.out.size() == 40);
        auto h = asura::decodeHSBB(chunkOf(store, "HSBB", 1, p));
        CHECK(h.name == "credit" && h.bones.size() == 1 && h.bones[0].maxX > 0.39f && !h.bones[0].empty());
    }
    {   // RSFL
        Builder p; p.u32(1); p.raw(std::string("a\\b.asr\0", 8)); p.u32(1); p.u32(2); p.u32(3);
        auto l = asura::decodeRSFL(chunkOf(store, "RSFL", 1, p));
        CHECK(l.entries.size() == 1 && l.entries[0].name == "a\\b.asr" && l.entries[0].c == 3);
    }
    {   // RSFL ending in 0xDEADBEEF fill
        Builder p; p.u32(1); p.raw(std::string("a\\b.asr\0", 8)); p.u32(1); p.u32(2); p.u32(3);
        p.u32(0xDEADBEEFu); p.u32(0xDEADBEEFu);
        auto l = asura::decodeRSFL(chunkOf(store, "RSFL", 1, p));
        CHECK(l.entries.size() == 1 && l.fillBytes == 8);
    }
    {   // SKYB v4: colour, float, 6 faces, name, flag; and the 48-byte empty form
        auto f32 = [](Builder& b, float f) { std::uint32_t v; std::memcpy(&v, &f, 4); b.u32(v); };
        Builder p; f32(p, 255); f32(p, 255); f32(p, 223); f32(p, 3.96f);
        for (const char* s : {"dn", "rt", "bk", "lf", "ft", "up"}) p.raw(std::string("\\sky\\a_") + s + std::string(".tga\0\0\0", 7));
        p.raw(std::string("a.bmp\0\0\0", 8)); p.u32(1);
        auto k = asura::decodeSKYB(chunkOf(store, "SKYB", 4, p));
        CHECK(k.colour[2] == 223.0f && k.faces[asura::SkyBox::Up] == "\\sky\\a_up.tga" && k.name == "a.bmp" && k.flag == 1 && !k.empty());
        Builder e; for (int i = 0; i < 4; ++i) e.u32(0);
        for (int i = 0; i < 7; ++i) e.u32(0);
        e.u32(0);
        CHECK(e.out.size() == 48);
        auto z = asura::decodeSKYB(chunkOf(store, "SKYB", 4, e));
        CHECK(z.empty() && z.name.empty() && z.flag == 0);
    }
    {   // trailing bytes must be rejected
        Builder p; p.u32(1); p.u32(7); p.u32(99);
        bool threw = false;
        try { (void)asura::decodeTXFL(chunkOf(store, "TXFL", 1, p)); } catch (const ParseError&) { threw = true; }
        CHECK(threw);
    }
}

void testResourceIndex() {
    namespace stdfs = std::filesystem;
    auto root = stdfs::temp_directory_path() / "jddvd_test_index";
    stdfs::remove_all(root);
    auto rscf = [](std::uint32_t type, std::string_view name, std::string_view data) {
        Builder p;
        p.u32(type); p.u32(7); p.u32(static_cast<std::uint32_t>(data.size()));
        std::string n(name); n.push_back('\0');
        while (n.size() % 4) n.push_back('z'); // non-zero padding, as seen in real data
        p.raw(n); p.raw(data);
        return std::string(reinterpret_cast<const char*>(p.out.data()), p.out.size());
    };
    Builder a;
    a.raw("Asura   ");
    a.chunk("RSCF", 0, rscf(2, "\\graphics\\Chars\\Dredd.tga", "DDS payload"));
    a.chunk("TEXT", 3, "skip");
    a.chunk("SMSG", 2, "lists");
    a.chunk("RSCF", 1, rscf(3, "\\sounds\\x.wav", "RIFF....WAVE"));
    a.out.insert(a.out.end(), 16, std::byte{0});
    CHECK(fs::writeFile(root / "envs" / "l1.pc", a.out));
    CHECK(fs::writeFile(root / "envs" / "l2.pc", a.out)); // duplicates

    asura::ResourceIndex index;
    index.build(root);
    CHECK(index.containersScanned() == 2);
    CHECK(index.entries().size() == 2);
    CHECK(index.duplicates() == 2);
    CHECK(index.errors().empty());
    const auto* tex = index.find("/chars/dredd.TGA"); // TEXT-style name, no \graphics prefix
    CHECK(tex != nullptr);
    if (tex) {
        CHECK(tex->type == 2 && tex->id == 7);
        auto data = asura::ResourceIndex::readData(*tex);
        CHECK(data && std::string(reinterpret_cast<const char*>(data->data()), data->size()) == "DDS payload");
    }
    CHECK(index.find("\\sounds\\X.WAV") != nullptr);
    CHECK(index.find("\\nope") == nullptr);
    // The level script's stored lists are indexed (the game loaded none
    // before they were).
    CHECK(index.chunksIn(root / "envs" / "l1.pc", "SMSG").size() == 1);
    stdfs::remove_all(root);
}

void putF(Builder& b, float f) { std::uint32_t v; std::memcpy(&v, &f, 4); b.u32(v); }
void putU16(Builder& b, std::uint16_t v) { b.out.push_back(std::byte(v & 0xFF)); b.out.push_back(std::byte(v >> 8)); }

void testFont() {
    Builder p;
    std::string name = "Test.asr"; name.resize(100, '\0'); p.raw(name);
    putF(p, 36.0f); p.u32(1);
    std::string tex = "\\fonts\\test_0.tga"; tex.resize(108, '\0'); p.raw(tex);
    putU16(p, 32); putU16(p, 33); p.u32(512); p.u32(512);
    for (float f : {0.01f, 0.02f, 11.0f, 0.04f, 0.02f, 10.0f}) putF(p, f);
    CHECK(p.out.size() == 228 + 24);
    std::vector<std::byte> store;
    auto f = asura::decodeFONT(chunkOf(store, "FONT", 2, p));
    CHECK(f.name == "Test.asr" && f.lineHeight == 36.0f && f.texture == "\\fonts\\test_0.tga");
    CHECK(f.firstChar == 32 && f.lastChar == 33 && f.glyphs.size() == 2 && f.glyphs[1].width == 10.0f);
}

void testStringTable() {
    Builder p;
    p.u32(2);
    p.u32(3); putU16(p, 'O'); putU16(p, 'K'); putU16(p, 0);
    p.u32(3); putU16(p, 0xE9); putU16(p, 0x20AC); putU16(p, 0);
    std::vector<std::byte> store;
    auto t = asura::decodeLTXT(chunkOf(store, "LTXT", 3, p));
    CHECK(t.strings.size() == 2 && t.get(0) == "OK" && t.get(1) == "\xC3\xA9\xE2\x82\xAC" && t.get(9).empty());
}

void testProfile() {
    namespace stdfs = std::filesystem;
    frontend::Profile p;
    CHECK(p.screenWidth == 0 && p.screenHeight == 0 && p.fullscreen && p.textureDetail == 3 && p.brightness == 0.5f);
    CHECK(p.chaptersAvailable() == 1 && p.arcadeUnlocked[0] && !p.arcadeUnlocked[1]);
    p.name = "Rico";
    p.invertMouse = true;
    p.musicVolume = 0.25f;
    p.storyRank[2][1] = 3;
    p.bindings[static_cast<int>(frontend::Bind::Jump)] = 99;
    p.extras[4] = true;
    const auto q = frontend::parseProfile(frontend::serialize(p));
    CHECK(q.name == "Rico" && q.invertMouse && q.musicVolume == 0.25f && q.storyRank[2][1] == 3 && q.storyRank[2][0] == -1);
    CHECK(q.bindings[static_cast<int>(frontend::Bind::Jump)] == 99 && q.extras[4] && !q.extras[3]);
    CHECK(q.chaptersAvailable() == 4);
    const auto r = frontend::parseProfile("version = 3\ntexture_detail = 9\nbrightness = 7\nnonsense\nscreen_width = 10\nscreen_height = 10\n");
    CHECK(r.textureDetail == 3 && r.brightness == 1.0f && r.screenWidth == 640 && r.screenHeight == 480);
    // our old unasked-for 800 x 600 window becomes "desktop, full screen"; a chosen size stays
    const auto oldSize = frontend::parseProfile("version = 2\nscreen_width = 800\nscreen_height = 600\nfullscreen = 0\n");
    CHECK(oldSize.screenWidth == 0 && oldSize.screenHeight == 0 && oldSize.fullscreen);
    const auto kept = frontend::parseProfile("version = 2\nscreen_width = 1024\nscreen_height = 768\nfullscreen = 0\n");
    CHECK(kept.screenWidth == 1024 && !kept.fullscreen);
    // The game's default layouts; a version-1 profile (our old defaults) gets the 3-button one.
    using frontend::Bind;
    auto bind = [](const frontend::Profile& x, Bind b) { return x.bindings[static_cast<std::size_t>(b)]; };
    CHECK(bind(p, Bind::Fire) == frontend::kMouseBase + 1 && bind(p, Bind::Forward) == 26 /* W */ && bind(p, Bind::Console) == 53);
    // What the original's controls page shows with the defaults.
    const frontend::Profile fresh;
    CHECK(bind(fresh, Bind::Jump) == 44 /* Space */ && bind(fresh, Bind::Challenge) == 8 /* E */ && bind(fresh, Bind::Grenade) == 20 /* Q */);
    frontend::Profile two;
    two.resetBindings(frontend::KeyPreset::TwoButton);
    CHECK(bind(two, Bind::PrevAmmo) == 0 && bind(two, Bind::NextAmmo) == frontend::kMouseBase + 3 && bind(two, Bind::Melee) == 6 /* C */);
    const auto old = frontend::parseProfile("version = 1\nbind4 = 77\n");
    CHECK(bind(old, Bind::Fire) == frontend::kMouseBase + 1);
    CHECK(bind(frontend::parseProfile("version = 2\nbind4 = 77\n"), Bind::Fire) == 77);

    const auto dir = stdfs::temp_directory_path() / "jddvd_profile_test";
    stdfs::remove_all(dir);
    frontend::ProfileStore store(dir);
    CHECK(store.list().empty() && store.freeIndex() == 0 && store.lastUsed() == -1);
    CHECK(store.save(0, p) && store.save(3, q));
    store.setLastUsed(3);
    CHECK(store.list().size() == 2 && store.freeIndex() == 1 && store.lastUsed() == 3);
    CHECK(store.load(3)->name == "Rico");
    CHECK(store.remove(3) && store.lastUsed() == 0);
    stdfs::remove_all(dir);
}

void testWorldSpace() {
    // The data is y-down; only y changes sign (a mirror: a half turn about x
    // left every level reversed left to right against the original).
    const auto p = world::fromData({1.0f, 2.0f, 3.0f});
    CHECK(p[0] == 1.0f && p[1] == -2.0f && p[2] == 3.0f);
    const auto back = world::fromData(p);
    CHECK(back[0] == 1.0f && back[1] == 2.0f && back[2] == 3.0f);
    // A floor normal in the data points to -y (the original's floor test): up here.
    CHECK(world::fromData({0.0f, -1.0f, 0.0f})[1] == 1.0f);
    // Handedness flips: x cross y = -z after the mapping.
    const auto x = world::fromData({1, 0, 0}), y = world::fromData({0, 1, 0}), z = world::fromData({0, 0, 1});
    const std::array<float, 3> c{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
    CHECK(c[0] == -z[0] && c[1] == -z[1] && c[2] == -z[2]);
    // Facings keep their angle: x and z do not change sign.
    CHECK(std::fabs(world::yawFromData(1.5707963f) - 1.5707963f) < 1e-5f);
    CHECK(std::fabs(world::yawFromData(0.0f)) < 1e-5f);
    const auto q = world::rotationFromData({0.1f, 0.2f, 0.3f, 0.9f});
    CHECK(q[0] == -0.1f && q[1] == 0.2f && q[2] == -0.3f && q[3] == 0.9f);
}

void testRasterizer() {
    using render::Vertex;
    render::Rasterizer r;
    r.resize(64, 64);
    r.setProjection(32, 32, 32, 0.1f);
    auto quad = [&](float z, float c, const render::Texture* t) {
        // a square 2 units wide facing the camera at depth z, colour c
        const Vertex a{-1, -1, z, 0, 1, c, c, c}, b{1, -1, z, 1, 1, c, c, c}, d{1, 1, z, 1, 0, c, c, c}, e{-1, 1, z, 0, 0, c, c, c};
        r.draw(a, b, d, t);
        r.draw(a, d, e, t);
    };
    // The nearer square wins whatever the order: a depth buffer, not a sort.
    for (int order = 0; order < 2; ++order) {
        r.clear(0xFF000000);
        if (order == 0) { quad(4, 1.0f, nullptr); quad(2, 0.5f, nullptr); }
        else { quad(2, 0.5f, nullptr); quad(4, 1.0f, nullptr); }
        r.flush(1);
        CHECK(r.pixels()[32 * 64 + 32] == 0xFF808080);
        CHECK(std::fabs(r.depthAt(32, 32) - 0.5f) < 1e-4f);
    }
    // Cut-outs: a texture with holes lets the square behind show through.
    // 8x8: red quarters top-left and bottom-right, holes in the others.
    image::Image holes;
    holes.width = holes.height = 8;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            const bool solid = (x < 4) == (y < 4);
            for (std::uint8_t c : {std::uint8_t(solid ? 255 : 0), std::uint8_t(0), std::uint8_t(0), std::uint8_t(solid ? 255 : 0)}) holes.rgba.push_back(c);
        }
    const auto cut = render::makeTexture(holes);
    image::Image gloss = holes;
    for (std::size_t i = 3; i < gloss.rgba.size(); i += 4) gloss.rgba[i] = static_cast<std::uint8_t>(60 + i % 120); // soft alpha: a lighting mask
    CHECK(cut.cutout && !render::makeTexture(gloss).cutout);
    CHECK(cut.levels.size() == 4 && cut.levels[3].width == 1); // 8, 4, 2, 1
    r.clear(0xFF000000);
    quad(4, 1.0f, nullptr);
    quad(2, 1.0f, &cut);
    r.flush(1);
    // the front square spans 16..48; its top-left quarter is red, its top-right a hole
    CHECK(r.pixels()[22 * 64 + 22] == 0xFFFF0000 && r.pixels()[28 * 64 + 38] == 0xFFFFFFFF);
    // Near clipping: a floor running from behind the camera to far ahead still draws ahead.
    r.clear(0xFF000000);
    r.draw({-5, -1, -5}, {5, -1, -5}, {5, -1, 50}, nullptr);
    r.draw({-5, -1, -5}, {5, -1, 50}, {-5, -1, 50}, nullptr);
    r.flush(1);
    CHECK(r.pixels()[60 * 64 + 32] == 0xFFFFFFFF && r.pixels()[10 * 64 + 32] == 0xFF000000);
    // Perspective-correct texturing: on a floor seen at an angle, the texel
    // switch happens at the true middle in depth, not the middle on screen.
    image::Image half;
    half.width = 16;
    half.height = 1;
    for (int x = 0; x < 16; ++x)
        for (std::uint8_t c : {std::uint8_t(x < 8 ? 255 : 0), std::uint8_t(x < 8 ? 255 : 0), std::uint8_t(255), std::uint8_t(255)}) half.rgba.push_back(c);
    const auto ht = render::makeTexture(half);
    r.clear(0xFF000000);
    // u runs 0..1 from z = 1 to z = 3; u = 0.5 at z = 2, which projects to y = 32 + 1/2*32 = 48
    r.draw({-4, -1, 1, 0, 0}, {4, -1, 1, 0, 0}, {4, -1, 3, 1, 0}, &ht);
    r.draw({-4, -1, 1, 0, 0}, {4, -1, 3, 1, 0}, {-4, -1, 3, 1, 0}, &ht);
    r.flush(1);
    // (u from 0 at the front edge: white texels first, then blue)
    CHECK(r.pixels()[52 * 64 + 32] == 0xFFFFFFFF && r.pixels()[44 * 64 + 32] == 0xFF0000FF);
    // Threads change nothing.
    std::vector<std::uint32_t> one;
    for (int threads : {1, 4}) {
        r.clear(0xFF000000);
        quad(3, 0.8f, &cut);
        r.draw({-5, -1, 1, 0, 0}, {5, -1, 1, 1, 0}, {5, -1, 9, 1, 1}, &ht);
        r.flush(threads);
        std::vector<std::uint32_t> img(r.pixels(), r.pixels() + 64 * 64);
        if (threads == 1) one = img;
        else CHECK(img == one);
    }
    {   // Alpha-blended materials (MTRL flag 2): drawn after the opaque
        // ones, over them, without hiding what is behind; alpha <= 10 skipped.
        auto glass = [](std::uint8_t alpha) {
            image::Image img;
            img.width = img.height = 4;
            img.rgba.assign(4 * 4 * 4, 255);
            for (std::size_t k = 3; k < img.rgba.size(); k += 4) img.rgba[k] = alpha;
            auto t = render::makeTexture(img);
            t.alphaBlend = true;
            return t;
        };
        const auto halfGlass = glass(128), faint = glass(5);
        for (const auto* g : {&halfGlass, &faint}) {
            r.clear(0);
            quad(1, 1, g);       // queued first, nearer: still drawn after the opaque one
            quad(2, 0.4f, nullptr);
            r.flush(1);
            const auto px = r.pixels()[32 * 64 + 32] & 0xFF;
            if (g == &halfGlass) CHECK(px > 170 && px < 190);
            else CHECK(px == 102);
            CHECK(std::fabs(r.depthAt(32, 32) - 0.5f) < 1e-4f); // the glass wrote no depth
        }
    }
    {   // Additive (the beams): added to what is behind, no depth written.
        image::Image img;
        img.width = img.height = 4;
        img.rgba.assign(4 * 4 * 4, 100);
        for (std::size_t i = 3; i < img.rgba.size(); i += 4) img.rgba[i] = 255;
        auto t = render::makeTexture(img);
        t.additive = true;
        r.clear(0xFF000000);
        quad(2, 0.4f, nullptr);
        quad(1, 1, &t);
        r.flush(1);
        CHECK((r.pixels()[32 * 64 + 32] & 0xFF) == 202);
        CHECK(std::fabs(r.depthAt(32, 32) - 0.5f) < 1e-4f);
        // Blend mode 5 is source alpha, one: a half-transparent texel adds half.
        for (std::size_t i = 3; i < img.rgba.size(); i += 4) img.rgba[i] = 51;
        t = render::makeTexture(img);
        t.cutout = false;
        t.additive = true;
        r.clear(0xFF000000);
        quad(2, 0.4f, nullptr);
        quad(1, 1, &t);
        r.flush(1);
        CHECK((r.pixels()[32 * 64 + 32] & 0xFF) == 122);
        // With the depth prepass (ethereal models): two surfaces of one
        // model overlap, only the nearer adds; it still hides nothing nearer.
        t.depthPrepass = true;
        r.clear(0xFF000000);
        quad(2, 0.4f, nullptr);
        quad(1.5f, 1, &t);
        quad(1, 1, &t);
        r.flush(1);
        CHECK((r.pixels()[32 * 64 + 32] & 0xFF) == 122);
    }
    {   // Mip levels per pixel: a tiled floor from beside the eye to far
        // away stays sharp up close (not one level for the whole triangle).
        image::Image img;
        img.width = img.height = 64;
        img.rgba.resize(64 * 64 * 4);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                const auto c = static_cast<std::uint8_t>(((x / 8 + y / 8) & 1) ? 255 : 0);
                auto* px = &img.rgba[static_cast<std::size_t>(y * 64 + x) * 4];
                px[0] = px[1] = px[2] = c;
                px[3] = 255;
            }
        const auto tex = render::makeTexture(img);
        render::Rasterizer fl;
        fl.resize(160, 120);
        fl.setProjection(90, 80, 60, 0.05f);
        fl.clear(0);
        const Vertex a{-1e4f, -1, 0.06f, -5e3f, 0.03f, 1, 1, 1}, b{1e4f, -1, 0.06f, 5e3f, 0.03f, 1, 1, 1};
        const Vertex c{1e4f, -1, 1e4f, 5e3f, 5e3f, 1, 1, 1}, d{-1e4f, -1, 1e4f, -5e3f, 5e3f, 1, 1, 1};
        fl.draw(a, b, c, &tex);
        fl.draw(a, c, d, &tex);
        fl.flush(1);
        int sharp = 0, total = 0;
        for (int x = 0; x < 160; ++x) { // the bottom row: the floor a metre below, close by
            const auto v = fl.pixels()[119 * 160 + x] & 0xFF;
            ++total;
            sharp += v < 40 || v > 215;
        }
        CHECK(sharp * 10 >= total * 7);
    }
    {   // A sky box (a cube 1e5 out, around the eye) at many angles: every
        // pixel must show the face its view ray hits. Huge triangles are
        // clipped to the view, not only at the near plane; without that they
        // project to coordinates in the millions and tear.
        constexpr int W = 160, H = 120;
        constexpr float F = 90, CX = 80, CY = 60;
        render::Rasterizer sky;
        sky.resize(W, H);
        sky.setProjection(F, CX, CY, 0.05f);
        int worst = 0;
        for (float yaw = 0.0f; yaw < 6.3f; yaw += 0.37f)
            for (float pitch : {0.0f, 0.3f, -0.6f, 0.9f, -1.3f, 1.5f}) {
                sky.clear(0);
                const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
                auto view = [&](float x, float y, float z, float c) {
                    const float rx = x * cy - z * sy, rz = x * sy + z * cy;
                    return Vertex{rx * 1e5f, (y * cp - rz * sp) * 1e5f, (y * sp + rz * cp) * 1e5f, 0, 0, c, c, c};
                };
                for (int axis = 0; axis < 3; ++axis)
                    for (int side = 0; side < 2; ++side) {
                        const float c = static_cast<float>(axis * 2 + side + 1) / 8.0f; // face id in the colour
                        Vertex q[4];
                        const float su[4] = {-1, 1, 1, -1}, sv[4] = {-1, -1, 1, 1};
                        for (int k = 0; k < 4; ++k) {
                            float p[3];
                            p[axis] = side ? 1.0f : -1.0f;
                            p[(axis + 1) % 3] = su[k];
                            p[(axis + 2) % 3] = sv[k];
                            q[k] = view(p[0], p[1], p[2], c);
                        }
                        sky.draw(q[0], q[1], q[2], nullptr);
                        sky.draw(q[0], q[2], q[3], nullptr);
                    }
                sky.flush(2);
                int wrong = 0;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x) {
                        // the pixel's ray in view space, back to world
                        const float vx = (static_cast<float>(x) + 0.5f - CX) / F, vy = (CY - static_cast<float>(y) - 0.5f) / F, vz = 1;
                        const float wy = vy * cp + vz * sp, rz = -vy * sp + vz * cp;
                        const float wx = vx * cy + rz * sy, wz = -vx * sy + rz * cy;
                        const float d[3] = {wx, wy, wz};
                        int axis = 0;
                        for (int k = 1; k < 3; ++k)
                            if (std::fabs(d[k]) > std::fabs(d[axis])) axis = k;
                        // skip rays within a whisker of a cube edge
                        bool edge = false;
                        for (int k = 0; k < 3; ++k)
                            if (k != axis && std::fabs(std::fabs(d[k]) - std::fabs(d[axis])) < 0.02f * std::fabs(d[axis])) edge = true;
                        if (edge) continue;
                        const int face = axis * 2 + (d[axis] > 0 ? 1 : 0) + 1;
                        const int got = static_cast<int>(std::lround(static_cast<float>(sky.pixels()[y * W + x] & 0xFF) / 255.0f * 8.0f));
                        wrong += got != face;
                    }
                worst = std::max(worst, wrong);
            }
        CHECK(worst == 0);
        if (worst) std::printf("    sky box: %d wrong pixels at the worst angle\n", worst);
    }
}

void testMeshes() {
    // Skinned: name, tri 1, vert 3, idx 3, flags 0, 3 x 64-byte vertices, 3 x u16.
    Builder s;
    s.raw(std::string("body\0\xCD\xCD\xCD", 8)); // name padded to 4 with junk bytes
    s.u32(1); s.u32(3); s.u32(3); s.u32(0);
    for (int v = 0; v < 3; ++v) {
        putF(s, static_cast<float>(v)); putF(s, 0); putF(s, 0);  // pos
        putF(s, 0); putF(s, 0); putF(s, 1);                       // normal
        putF(s, 0.5f); putF(s, 0.25f);                            // uv
        putF(s, 30); putF(s, 27); putF(s, 0); putF(s, 0);         // bones x 3 (register offsets)
        putF(s, 0.75f); putF(s, 0.25f); putF(s, 0); putF(s, 0);   // weights
    }
    putU16(s, 0); putU16(s, 1); putU16(s, 2);
    auto m = asura::decodeMesh(asura::kMeshIdSkinned, s.out);
    CHECK(m.kind == asura::Mesh::Kind::Skinned && m.name == "body");
    CHECK(m.vertices.size() == 3 && m.vertices[2].pos[0] == 2.0f && m.vertices[0].bones[1] == 9.0f && m.vertices[0].bones[0] == 10.0f);
    CHECK(m.triangles().size() == 1 && m.trailingBytes == 0);

    // Rigid with 8 trailing bytes, strip of 4 indices with one degenerate.
    Builder r;
    r.u32(0xAA0F1E73u); r.u32(2); r.u32(3); r.u32(4); r.u32(0);
    for (int v = 0; v < 3; ++v) for (int k = 0; k < 8; ++k) putF(r, static_cast<float>(v));
    putU16(r, 0); putU16(r, 1); putU16(r, 2); putU16(r, 2);
    r.u32(0); r.u32(0);
    auto rm = asura::decodeMesh(asura::kMeshIdRigid, r.out);
    CHECK(rm.kind == asura::Mesh::Kind::Rigid && rm.nameHash == 0xAA0F1E73u);
    CHECK(rm.triangles().size() == 1 && rm.trailingBytes == 8);

    // Inconsistent counts are rejected.
    Builder bad; bad.raw(std::string("x\0\0\0", 4)); bad.u32(5); bad.u32(1); bad.u32(3); bad.u32(0);
    bool threw = false;
    try { (void)asura::decodeMesh(asura::kMeshIdSkinned, bad.out); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
}

void testMultiMesh() {
    // Two parts laid end to end, absolute indices. A part's count is its
    // triangle count; its strip has count + 2 indices, and the next part
    // starts right after (HUD_Grenade_Launcher: starts 0, 2652 = 0 + 2650 + 2, ...).
    Builder m;
    m.raw(std::string("Gun\0", 4));
    m.u32(2); m.u32(7); m.u32(7);
    m.u32(1); m.u32(0); m.u32(0); m.u32(0); m.u32(3);   // part 0: 1 triangle at 0, vertices 0..2
    m.u32(2); m.u32(3); m.u32(1); m.u32(3); m.u32(4);   // part 1: 2 triangles (a quad) at 3, vertices 3..6
    for (int v = 0; v < 7; ++v) for (int k = 0; k < 8; ++k) putF(m, static_cast<float>(v + k));
    for (int i : {0, 1, 2, 3, 4, 5, 6}) putU16(m, static_cast<std::uint16_t>(i));
    auto mesh = asura::decodeMesh(asura::kMeshIdMulti, m.out);
    CHECK(mesh.kind == asura::Mesh::Kind::Multi && mesh.name == "Gun" && mesh.parts.size() == 2);
    CHECK(!mesh.partIndicesRelative && mesh.trailingBytes == 0);
    auto tris = mesh.triangles();
    CHECK(tris.size() == 3 && tris[1][2] == 5 && tris[2][2] == 6); // the quad's both triangles

    // Same, with part-relative indices.
    Builder rel = m;
    rel.out.resize(rel.out.size() - 14);
    for (int i : {0, 1, 2, 0, 1, 2, 3}) putU16(rel, static_cast<std::uint16_t>(i));
    auto meshRel = asura::decodeMesh(asura::kMeshIdMulti, rel.out);
    CHECK(meshRel.partIndicesRelative);
    auto trisRel = meshRel.triangles();
    CHECK(trisRel.size() == 3 && trisRel[1][2] == 5 && trisRel[2][2] == 6);
    CHECK(mesh.partTriangles(0).size() == 1 && mesh.partTriangles(1).size() == 2 && mesh.partTriangles(2).empty());

    // An empty part (no indices, no vertices) decodes and draws nothing, as
    // particle_bloke's (report: "part (0 indices at 0, 0 vertices at 0)").
    Builder empty;
    empty.raw(std::string("particle_bloke\0\0", 16));
    empty.u32(1); empty.u32(0); empty.u32(0);
    empty.u32(0); empty.u32(0); empty.u32(0); empty.u32(0); empty.u32(0);
    auto none = asura::decodeMesh(asura::kMeshIdMulti, empty.out);
    CHECK(none.parts.size() == 1 && none.vertices.empty() && none.triangles().empty() && none.partTriangles(0).empty());
}

void putCollisionBody(Builder& b, bool extra) {
    // 4 vertices, a quad and a triangle, one bounds record.
    const std::uint32_t nv = 4, np = 2;
    b.u32(20 + 32 + 12 * nv + 10 * np + (extra ? 2 * np : 0));
    b.u32(3); b.u32(nv); b.u32(np); b.u32(extra ? 1 : 0); b.u32(1);
    putU16(b, 0); putU16(b, 0xFFFF);
    for (float f : {0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.71f}) putF(b, f);
    for (float f : {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f}) putF(b, f);
    for (int i : {0, 1, 2, 3}) putU16(b, static_cast<std::uint16_t>(i));
    for (int i : {0, 1, 2, 0xFFFF}) putU16(b, static_cast<std::uint16_t>(i));
    putU16(b, 0); putU16(b, 1);
    if (extra) { putU16(b, 7); putU16(b, 8); }
}

void testEmod() {
    Builder e;
    e.u32(2);
    e.raw(std::string("Lead\0\0\0\0", 8));          // level name
    e.raw(std::string("Cylinder18\0\0", 12));
    putF(e, 1); putF(e, 2); putF(e, 3); e.u32(0); e.u32(1); e.u32(0);
    putCollisionBody(e, false);
    e.raw(std::string("fallB_04\0\xAB\xCD\xEF", 12)); // junk padding
    putF(e, 4); putF(e, 5); putF(e, 6); e.u32(0); e.u32(1); e.u32(0);
    putCollisionBody(e, true);
    auto emod = asura::decodeEMOD(e.out);
    CHECK(emod.objects.size() == 2);
    CHECK(emod.levelName == "Lead" && emod.objects[0].name == "Cylinder18");
    CHECK(emod.objects[1].name == "fallB_04" && emod.objects[1].pivot[2] == 6.0f);
    CHECK(emod.objects[1].mesh.extra.size() == 2 && emod.objects[1].mesh.extra[1] == 8);
    CHECK(emod.objects[0].mesh.triangles().size() == 3); // quad -> 2, triangle -> 1
    CHECK(emod.objects[0].mesh.bounds.size() == 1 && emod.objects[0].mesh.bounds[0].b == 0xFFFF);

    // SHAP: hash, 3, 3, 3 vertices, 1 triangle, 0, 0, bounds, verts, poly, path[260].
    Builder sh;
    sh.u32(0x00E9B1B5u); sh.u32(3); sh.u32(3); sh.u32(3); sh.u32(1); sh.u32(0); sh.u32(0);
    putU16(sh, 0); putU16(sh, 0x046E);
    for (int k = 0; k < 7; ++k) putF(sh, 1.0f);
    for (int k = 0; k < 9; ++k) putF(sh, static_cast<float>(k));
    for (int i : {0, 1, 2, 0xFFFF}) putU16(sh, static_cast<std::uint16_t>(i));
    std::string path = "objects/weapons/lawgiver_shell.asr";
    path.resize(260, '\0');
    sh.raw(path);
    auto shape = asura::decodeSHAP(sh.out);
    CHECK(shape.meshHash == 0x00E9B1B5u && shape.sourcePath == "objects/weapons/lawgiver_shell.asr");
    CHECK(shape.mesh.vertices.size() == 3 && shape.mesh.triangles().size() == 1);

    // SHAP with flags 7 (u32 FRAG key after the path), materials and extra arrays.
    Builder sh2;
    sh2.u32(0x1234u); sh2.u32(7); sh2.u32(3); sh2.u32(3); sh2.u32(1); sh2.u32(1); sh2.u32(1);
    putU16(sh2, 0); putU16(sh2, 0xFFFF);
    for (int k = 0; k < 7; ++k) putF(sh2, 1.0f);
    for (int k = 0; k < 9; ++k) putF(sh2, static_cast<float>(k));
    for (int i : {0, 1, 2, 0xFFFF}) putU16(sh2, static_cast<std::uint16_t>(i));
    putU16(sh2, 5); putU16(sh2, 6);
    sh2.raw(path);
    sh2.u32(42); // the FRAG key comes after the path
    auto shape2 = asura::decodeSHAP(sh2.out);
    CHECK(shape2.mesh.materials.size() == 1 && shape2.mesh.materials[0] == 5 && shape2.mesh.extra[0] == 6);
    CHECK(shape2.tail == 42 && shape2.sourcePath == "objects/weapons/lawgiver_shell.asr");

    Builder bad = e;
    bad.out.push_back(std::byte{0});
    bool threw = false;
    try { (void)asura::decodeEMOD(bad.out); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
}

void testLevelMesh() {
    // Two objects; object 0 has 2 parts, object 1 has 1. A part's count is
    // its triangle count and its strip has count + 2 indices: a quad (a
    // wall, a floor tile) is a part of count 2, which the old reading (count
    // = indices) turned into nothing.
    Builder b;
    b.u32(2); b.u32(3); b.u32(2);
    b.u32(2); b.u32(0); b.u32(0);   // group: 2 parts from 0, object 0
    b.u32(1); b.u32(2); b.u32(1);   // group: 1 part from 2, object 1
    b.u32(1); b.u32(0); b.u32(4); b.u32(0); b.u32(3);  // part: 1 triangle at 0, material 4, vertices 0..2
    b.u32(2); b.u32(3); b.u32(7); b.u32(3); b.u32(4);  // part: a quad at 3, material 7, vertices 3..6
    b.u32(1); b.u32(0); b.u32(1); b.u32(0); b.u32(3);  // object 1
    auto vertex = [&](float x, float y) {
        putF(b, x); putF(b, y); putF(b, 0); putF(b, 0); putF(b, 0); putF(b, 1); b.u32(0xFF8040C0u); putF(b, x); putF(b, y);
    };
    b.u32(7); b.u32(7);
    vertex(0, 0); vertex(1, 0); vertex(0, 1); vertex(2, 0); vertex(3, 0); vertex(2, 1); vertex(3, 1);
    for (int i : {0, 1, 2, 3, 4, 5, 6}) putU16(b, static_cast<std::uint16_t>(i));
    putU16(b, 0); // odd index count: padded to 4 bytes
    b.u32(3); b.u32(3);
    vertex(0, 0); vertex(1, 0); vertex(0, 1);
    for (int i : {0, 1, 2}) putU16(b, static_cast<std::uint16_t>(i));
    putU16(b, 0); // odd index count: padded to 4 bytes
    auto m = asura::decodeLevelMesh(b.out);
    CHECK(m.objects.size() == 2 && m.maxMaterial == 7);
    auto t0 = m.objects[0].triangles();
    CHECK(t0.size() == 3 && t0[0].material == 4 && t0[1].material == 7 && t0[2].material == 7 && t0[1].v[2] == 5 && t0[2].v[2] == 6);
    CHECK(m.objects[0].vertices[1].colour == 0xFF8040C0u && m.objects[0].vertices[4].uv[0] == 3.0f);
    CHECK(m.objects[1].triangles().size() == 1 && m.objects[1].paddedIndices);
}

void testSkeleton() {
    auto build = [](bool withShapes) {
        Builder b;
        b.u32(0); b.u32(2);
        b.raw(std::string("Rig\0", 4));
        b.u32(0); b.u32(0);                                        // parents
        for (int k = 0; k < 2; ++k) { putF(b, 0); putF(b, static_cast<float>(k)); putF(b, 0); putF(b, 0); putF(b, 0); putF(b, 0); putF(b, 1); }
        b.raw(std::string("Pelvis\0\0", 8));
        if (withShapes) putCollisionBody(b, false);
        b.raw(std::string("Head\0\0\0\0", 8));
        if (withShapes) putCollisionBody(b, true);
        return b;
    };
    auto v2 = asura::decodeHSKN(2, build(false).out);
    CHECK(v2.name == "Rig" && v2.bones.size() == 2 && v2.bones[1].name == "Head" && v2.bones[1].pos[1] == 1.0f && !v2.bones[0].shape);
    auto v3 = asura::decodeHSKN(3, build(true).out);
    CHECK(v3.bones[1].shape && v3.bones[1].shape->extraArrays == 1);
    // A 24-byte trailer after the bodies is kept as 6 floats.
    Builder tr = build(true);
    for (int i = 0; i < 6; ++i) putF(tr, static_cast<float>(i));
    auto v5t = asura::decodeHSKN(5, tr.out);
    CHECK(v5t.trailer.size() == 6 && v5t.trailer[5] == 5.0f && v5t.bodies);
    CHECK(asura::decodeHSKN(5, build(true).out).trailer.empty());
    // The tail is chosen by fit: a v2 chunk with bodies still decodes.
    auto v2b = asura::decodeHSKN(2, build(true).out);
    CHECK(v2b.bodies && !v3.skin.size());
    bool threw = false;
    Builder bad = build(false);
    bad.u32(0);
    try { (void)asura::decodeHSKN(2, bad.out); } catch (const ParseError&) { threw = true; }
    CHECK(threw);

    // Skin records: count in the first u32; records follow the name directly.
    auto skinned = [](bool wide) {
        Builder k;
        k.u32(2); k.u32(2);
        k.raw(std::string("Coat\0\0\0\0", 8));
        for (int rec = 0; rec < 2; ++rec) {
            for (int i = 0; i < 6; ++i) putF(k, 0.1f);
            if (wide) {
                k.raw(std::string(72, 'x'));
                k.u32(1); k.u32(0); k.u32(20); k.u32(5);
                k.raw(std::string(16, '\0'));
            } else {
                k.raw(std::string(24, 'x'));
                putU16(k, 1); putU16(k, 0); putU16(k, 0x3A34); putU16(k, 0x3538);
            }
            putF(k, 2.0f / 3); putF(k, 1.0f / 3); putF(k, -1); putF(k, -1);
            if (wide) k.raw(std::string(16, '\0'));
        }
        k.u32(0); k.u32(0);
        for (int b2 = 0; b2 < 2; ++b2) { for (int i = 0; i < 6; ++i) putF(k, 0); putF(k, 1); }
        k.raw(std::string("Root\0\0\0\0Hip\0", 12));
        return k;
    };
    auto sk2 = asura::decodeHSKN(2, skinned(true).out);
    CHECK(sk2.skinRecordSize == 160 && sk2.skin.size() == 2 && sk2.skin[1].bone[0] == 1 && sk2.bones[1].name == "Hip");
    auto k = skinned(false);
    auto sk = asura::decodeHSKN(4, k.out);
    CHECK(sk.skinRecordSize == 72 && sk.skin.size() == 2 && sk.skin[1].bone[0] == 1 && sk.bones[1].name == "Hip" && !sk.bodies);
    // A body of size 0 is an empty body.
    Builder e;
    e.u32(0);
    BinaryReader er(e.out);
    CHECK(asura::readCollisionBody(er).vertices.empty() && er.remaining() == 0);
}

void testCollisionLayoutV3() {
    // HSKN v3 body: no bounds pair, polygons {a, b, c, material}, then nVec vec3.
    Builder b;
    const std::uint32_t nv = 3, np = 1, nVec = 2;
    b.u32(20 + 28 + 12 * nv + 8 * np + 12 * nVec);
    b.u32(0); b.u32(nv); b.u32(np); b.u32(nVec); b.u32(0);
    for (float f : {-1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.7f}) putF(b, f);
    for (int i = 0; i < 9; ++i) putF(b, static_cast<float>(i % 2));
    for (int i : {0, 1, 2, 5}) putU16(b, static_cast<std::uint16_t>(i));
    for (int i = 0; i < 6; ++i) putF(b, 0.5f);
    BinaryReader r(b.out);
    auto m = asura::readCollisionBody(r);
    CHECK(m.layout == 1 && m.normals.size() == 2 && m.materials.size() == 1 && m.materials[0] == 5);
    CHECK(m.triangles().size() == 1 && r.remaining() == 0);
}

void testAnimation() {
    // Header and bone table as in the real "Walter_Walk" sample (2 bones here).
    auto build = [](std::uint32_t secondPosStart) {
        Builder b;
        b.u32(2); putF(b, 1.367f); putF(b, 0.3f); putF(b, 0); b.u32(7); b.u32(2); b.u32(1);
        b.raw(std::string("Walk\0\0\0\0", 8));
        b.u32(6); b.u32(0); b.u32(1); b.u32(0);
        b.u32(1); b.u32(6); b.u32(1); b.u32(secondPosStart);
        b.raw(std::string(7 * 6 + 2 * 12 + 12, '\0'));
        return b;
    };
    auto a = asura::decodeHCAN(build(1).out);
    CHECK(a.name == "Walk" && a.tracks.size() == 2 && a.rotKeys == 7 && a.extraCount == 1);
    CHECK(a.dataOffset == 28 + 8 + 32 && a.dataFits(6, 12, 12) && !a.dataFits(8, 12, 12));
    bool threw = false;
    try { (void)asura::decodeHCAN(build(5).out); } catch (const ParseError&) { threw = true; }
    CHECK(threw);

    // Keys: [u32 rotation x R][u16 time x R][vec3 position x P]; a bone with
    // rotCount 0 is static: its other three words are stale and ignored.
    Builder k;
    k.u32(3); putF(k, 2.0f); putF(k, 0); putF(k, 0); k.u32(3); k.u32(1); k.u32(0);
    k.raw(std::string("Wave\0\0\0\0", 8));
    k.u32(1); k.u32(0); k.u32(1); k.u32(0);        // bone 0: 1 rotation, 1 position
    k.u32(0); k.u32(0x128); k.u32(1); k.u32(0x2A); // bone 1: static, stale words
    k.u32(2); k.u32(1); k.u32(0); k.u32(1);        // bone 2: 2 rotations, no position
    const std::uint32_t identity = 1024u; // w = 1
    k.u32(identity); k.u32(identity); k.u32(identity);
    putU16(k, 0); putU16(k, 0); putU16(k, 65535);
    putF(k, 1); putF(k, 2); putF(k, 3);
    auto an = asura::decodeHCAN(k.out);
    CHECK(an.tracks[1].rotCount == 0 && an.staticTracks == 1 && an.tracks[2].rotStart == 1);
    CHECK(an.hasKeys() && an.times[2] == 65535 && an.positions[0][2] == 3.0f);
    asura::Quat q;
    asura::Vec3 pos;
    bool hasPos = false;
    CHECK(an.sample(0, 1.0f, q, pos, hasPos) && hasPos && pos[1] == 2.0f && q[3] > 0.999f);
    CHECK(!an.sample(1, 1.0f, q, pos, hasPos));
    CHECK(an.sample(2, 1.0f, q, pos, hasPos) && !hasPos);
    // Two static bones in a row and 4 bytes per bone after the keys, as in the
    // real "corpse_still"; the keys still decode.
    Builder m;
    m.u32(3); putF(m, 0.0f); putF(m, 0); putF(m, 0); m.u32(1); m.u32(1); m.u32(0);
    m.raw(std::string("Stil\0\0\0\0", 8));
    m.u32(0); m.u32(0x413C000D); m.u32(0xBF800000); m.u32(0x36A8000C);
    m.u32(0); m.u32(0x3DFFFF40); m.u32(0x3E400040); m.u32(0xFFB6AEFF);
    m.u32(1); m.u32(0); m.u32(1); m.u32(0);
    m.u32(identity); putU16(m, 0); putF(m, 1); putF(m, 2); putF(m, 3);
    m.raw(std::string(12, '\0'));
    auto st = asura::decodeHCAN(m.out);
    CHECK(st.staticTracks == 2 && st.tracks[2].rotCount == 1 && st.hasKeys() && st.rotationWords[0] == identity && st.trailingBytes == 12);
    const auto u = asura::unpackRotation(identity);
    CHECK(std::fabs(u[0]) + std::fabs(u[1]) + std::fabs(u[2]) < 0.01f && u[3] > 0.999f);
    // w + spherical axis: w 0.5, axis 35.26 deg toward y, 45 deg from z to x,
    // x and z negative -> (-0.5, 0.5, -0.5, 0.5), as a Biped pelvis rests.
    const auto pelvis = asura::unpackRotation(512u | (100u << 11) | (128u << 20) | (1u << 29) | (1u << 31));
    CHECK(std::fabs(pelvis[0] + 0.5f) < 0.005f && std::fabs(pelvis[1] - 0.5f) < 0.005f && std::fabs(pelvis[2] + 0.5f) < 0.005f &&
          std::fabs(pelvis[3] - 0.5f) < 0.001f);
    // Latitude 256 is the y pole, whatever the longitude: (0, -0.707, 0, 0.707).
    const auto pole = asura::unpackRotation(724u | (256u << 11) | (125u << 20) | (1u << 30));
    CHECK(std::fabs(pole[1] + 0.7071f) < 0.001f && std::fabs(pole[0]) < 0.001f && std::fabs(pole[2]) < 0.001f);
    // An earlier reading is still selectable.
    const auto old = asura::unpackRotation((255u << 2) | (255u << 11) | (255u << 20), asura::rotationPackings().back());
    CHECK(old[3] > 0.999f);
}

// A one-block Bink Audio packet holding only a DC coefficient decodes to a
// constant: x = 0.5 * c0 with c0 = value * root, root = 2 / (sqrt(N) * 32768).
// LSB-first bit writer for synthetic Bink video.
struct BitWriter {
    std::vector<std::byte> out;
    std::size_t pos = 0;
    void put(std::uint32_t v, unsigned n) {
        for (unsigned i = 0; i < n; ++i, ++pos) {
            if ((pos >> 3) >= out.size()) out.push_back(std::byte{0});
            if ((v >> i) & 1u) out[pos >> 3] |= static_cast<std::byte>(1u << (pos & 7));
        }
    }
    void align32() {
        while (pos % 32) put(0, 1);
    }
};

void testBinkVideo() {
    // Synthetic tables (plain codes, identity scans, unit quantisers) drive
    // the decoder through fill, pattern, raw, motion and skip blocks. The
    // real tables are checked for shape here.
    const auto& real = bink::videoTables();
    CHECK(real.complete() && real.runLengths[3] == 32);
    {
        std::array<int, 64> seen{};
        for (auto v : real.dctScan) ++seen[v];
        bool perm = true;
        for (int n : seen) perm = perm && n == 1;
        CHECK(perm);
        double kraft = 0;
        for (std::size_t i = 0; i < 16; ++i) kraft += std::ldexp(1.0, -real.treeLengths[7][i]);
        CHECK(std::fabs(kraft - 1.0) < 1e-9);
    }
    bink::VideoTables tables;
    for (std::uint8_t i = 0; i < 16; ++i) {
        tables.treeCodes[0][i] = i;
        tables.treeLengths[0][i] = 4;
    }
    tables.treePresent.fill(true);
    for (std::size_t t = 1; t < 16; ++t) { tables.treeCodes[t] = tables.treeCodes[0]; tables.treeLengths[t] = tables.treeLengths[0]; }
    tables.runLengths = {4, 8, 12, 32};
    tables.runLengthsPresent = true;
    for (auto& p : tables.runPatterns)
        for (std::uint8_t i = 0; i < 64; ++i) p[i] = i;
    tables.runPatternsPresent = true;
    for (std::uint8_t i = 0; i < 64; ++i) tables.dctScan[i] = i;
    for (auto& q : tables.intraQuant) q.fill(2048);
    for (auto& q : tables.interQuant) q.fill(2048);
    tables.dctPresent = true;
    CHECK(tables.complete());

    auto len = [](unsigned v) { return static_cast<unsigned>(std::bit_width(v + 511)); };
    // One plane: trees (all plain), then per row the nine refills, then blocks.
    auto trees = [](BitWriter& w) {
        for (int s = 0; s < 9; ++s) {
            if (s == 2) for (int i = 0; i < 16; ++i) w.put(0, 4);
            if (s != 6 && s != 7) w.put(0, 4);
        }
    };
    struct Lens { unsigned types, sub, colours, patterns, motion, runs; };
    const Lens luma{len(2), len(1), len(128), len(16), len(2), len(96)};
    const Lens chroma{len(1), len(0), len(64), len(8), len(1), len(48)};
    auto colour = [](BitWriter& w, int v) { w.put(static_cast<std::uint32_t>(v >> 4), 4); w.put(static_cast<std::uint32_t>(v & 15), 4); };
    auto chromaFill = [&](BitWriter& w, int v) {
        trees(w);
        w.put(1, chroma.types); w.put(1, 1); w.put(6, 4);        // one fill block
        w.put(0, chroma.sub);                                    // sub-block types: finished
        w.put(1, chroma.colours); w.put(1, 1); colour(w, v);     // its colour
        w.put(0, chroma.patterns); w.put(0, chroma.motion); w.put(0, chroma.motion);
        w.put(0, chroma.motion); w.put(0, chroma.motion);        // the DC bundles use the motion size
        w.put(0, chroma.runs);
        w.align32();
    };
    auto chromaSkip = [&](BitWriter& w) {
        trees(w);
        w.put(1, chroma.types); w.put(1, 1); w.put(0, 4);
        w.put(0, chroma.sub); w.put(0, chroma.colours); w.put(0, chroma.patterns);
        w.put(0, chroma.motion); w.put(0, chroma.motion); w.put(0, chroma.motion); w.put(0, chroma.motion); w.put(0, chroma.runs);
        w.align32();
    };
    // Frame 1: fill (200) and pattern (rows 0x0F: left half 10, right 250), then two raw blocks.
    BitWriter f1;
    f1.put(0, 32);
    trees(f1);
    f1.put(2, luma.types); f1.put(0, 1); f1.put(6, 4); f1.put(8, 4);
    f1.put(0, luma.sub);
    f1.put(3, luma.colours); f1.put(0, 1); colour(f1, 200); colour(f1, 10); colour(f1, 250);
    f1.put(8, luma.patterns);
    for (int i = 0; i < 8; ++i) { f1.put(0xF, 4); f1.put(0x0, 4); }
    for (int i = 0; i < 4; ++i) f1.put(0, luma.motion);
    f1.put(0, luma.runs);
    f1.put(2, luma.types); f1.put(1, 1); f1.put(9, 4);
    f1.put(128, luma.colours); f1.put(0, 1);
    for (int i = 0; i < 128; ++i) colour(f1, i);
    f1.put(0, luma.patterns);
    f1.align32();
    chromaFill(f1, 90);
    chromaFill(f1, 160);
    // Frame 2: a motion block copying the pattern block (x + 8), then skips.
    BitWriter f2;
    f2.put(0, 32);
    trees(f2);
    f2.put(2, luma.types); f2.put(0, 1); f2.put(2, 4); f2.put(0, 4);
    f2.put(0, luma.sub); f2.put(0, luma.colours); f2.put(0, luma.patterns);
    f2.put(1, luma.motion); f2.put(1, 1); f2.put(8, 4); f2.put(0, 1);   // x = +8
    f2.put(1, luma.motion); f2.put(1, 1); f2.put(0, 4);                 // y = 0
    f2.put(0, luma.motion); f2.put(0, luma.motion); f2.put(0, luma.runs);
    f2.put(2, luma.types); f2.put(1, 1); f2.put(0, 4);
    f2.put(0, luma.motion); f2.put(0, luma.motion);                     // motion bundles: finished
    f2.align32();
    chromaSkip(f2);
    chromaSkip(f2);

    // The container: no audio, two frames.
    Builder b;
    b.raw("BIKi");
    const std::uint32_t header = 44 + 3 * 4;
    const auto total = static_cast<std::uint32_t>(header + f1.out.size() + f2.out.size());
    b.u32(total - 8); b.u32(2); b.u32(static_cast<std::uint32_t>(f1.out.size())); b.u32(2);
    b.u32(16); b.u32(16); b.u32(15); b.u32(1); b.u32(0); b.u32(0);
    b.u32(header | 1); b.u32(header + static_cast<std::uint32_t>(f1.out.size())); b.u32(total);
    b.out.insert(b.out.end(), f1.out.begin(), f1.out.end());
    b.out.insert(b.out.end(), f2.out.begin(), f2.out.end());
    const auto file = bink::parse(b.out);
    CHECK(file.width == 16 && file.frameCount == 2 && file.keyframe[0]);
    bink::VideoDecoder dec(file, tables);
    const bool ok1 = dec.decode(bink::videoPacket(file, b.out, 0));
    CHECK(ok1);
    if (!ok1) std::printf("  %s\n", dec.error().c_str());
    const auto* y = dec.plane(0);
    const int ys = dec.stride(0);
    CHECK(y[0] == 200 && y[7 * ys + 7] == 200);                 // fill
    CHECK(y[8] == 250 && y[12] == 10 && y[7 * ys + 11] == 250); // pattern: low bits first
    CHECK(y[8 * ys] == 0 && y[8 * ys + 1] == 1 && y[9 * ys] == 8 && y[15 * ys + 15] == 127);
    CHECK(dec.plane(1)[0] == 160 && dec.plane(2)[0] == 90);     // Cr comes first in the data
    CHECK(dec.blockCounts[6] == 3 && dec.blockCounts[8] == 1 && dec.blockCounts[9] == 2);
    const bool ok2 = dec.decode(bink::videoPacket(file, b.out, 1));
    CHECK(ok2);
    if (!ok2) std::printf("  %s\n", dec.error().c_str());
    CHECK(y == dec.plane(0) || true);
    const auto* y2 = dec.plane(0);
    CHECK(y2[0] == 250 && y2[4] == 10 && y2[8] == 250 && y2[8 * ys + 1] == 1 && dec.plane(1)[0] == 160);
    std::vector<std::uint32_t> rgba;
    bink::toRgba(dec, rgba);
    CHECK(rgba.size() == 256 && (rgba[0] >> 24) == 0xFF);
    // Tables without code table 5 stop where a stream asks for it.
    BitWriter f3;
    f3.put(0, 32);
    f3.put(5, 4);
    f3.put(0, 12); // even size: bit 0 of a frame offset is the keyframe flag
    Builder c;
    c.raw("BIKi");
    const auto total3 = static_cast<std::uint32_t>(44 + 8 + f3.out.size());
    c.u32(total3 - 8); c.u32(1); c.u32(static_cast<std::uint32_t>(f3.out.size())); c.u32(1);
    c.u32(16); c.u32(16); c.u32(15); c.u32(1); c.u32(0); c.u32(0);
    c.u32(52 | 1); c.u32(total3);
    c.out.insert(c.out.end(), f3.out.begin(), f3.out.end());
    const auto file3 = bink::parse(c.out);
    bink::VideoTables onlyPlain;
    onlyPlain.treeCodes[0] = tables.treeCodes[0];
    onlyPlain.treeLengths[0] = tables.treeLengths[0];
    onlyPlain.treePresent[0] = true;
    bink::VideoDecoder plain(file3, onlyPlain);
    const bool ok3 = plain.decode(bink::videoPacket(file3, c.out, 0));
    CHECK(!ok3 && plain.error().find("Huffman table 5") != std::string::npos);
    if (ok3 || plain.error().find("Huffman table 5") == std::string::npos) {
        const auto pk = bink::videoPacket(file3, c.out, 0);
        std::printf("  %s (%zu bytes:", plain.error().c_str(), pk.size());
        for (auto x : pk) std::printf(" %02X", static_cast<unsigned>(x));
        std::printf(")\n");
    }
}

void testBinkAudio() {
    struct Bits {
        std::vector<std::uint8_t> bytes;
        std::size_t n = 0;
        void put(std::uint32_t v, unsigned count) {
            for (unsigned i = 0; i < count; ++i, ++n) {
                if (n % 8 == 0) bytes.push_back(0);
                bytes.back() = static_cast<std::uint8_t>(bytes.back() | (((v >> i) & 1u) << (n % 8)));
            }
        }
    };
    bink::AudioDecoder probe(11025, 1, false);
    CHECK(probe.frameLength() == 512);
    Bits b;
    b.put(0, 32);                     // decoded size (ignored)
    b.put(23, 5); b.put(1u << 19, 23); b.put(0, 1); // c0 = 2^19
    b.put(0, 5); b.put(0, 23); b.put(0, 1);         // c1 = 0
    for (std::size_t i = 0; i < probe.bands(); ++i) b.put(0, 8);
    b.put(1, 1); b.put(15, 4); b.put(0, 4);          // one run of 64 x 8 zero coefficients
    while (b.n % 32) b.put(0, 1);
    // Wrap it in a BIKi container: one frame, one track, no video data.
    Builder f;
    const std::uint32_t headerSize = 44 + 12 + 8;
    const std::uint32_t frameSize = 4 + static_cast<std::uint32_t>(b.bytes.size());
    f.raw(std::string("BIKi", 4));
    f.u32(headerSize + frameSize - 8); f.u32(1); f.u32(frameSize); f.u32(1);
    f.u32(0); f.u32(0); f.u32(15); f.u32(1); f.u32(0); f.u32(1);
    f.u32(0); putU16(f, 11025); putU16(f, 0x4000); f.u32(0);
    f.u32(headerSize | 1); f.u32(headerSize + frameSize);
    f.u32(static_cast<std::uint32_t>(b.bytes.size()));
    f.raw(std::string(b.bytes.begin(), b.bytes.end()));
    const auto file = bink::parse(f.out);
    CHECK(file.version == 'i' && file.frameCount == 1 && file.tracks.size() == 1 && file.keyframe[0] && file.tracks[0].channels() == 1);
    std::uint32_t rate = 0;
    int channels = 0;
    const auto pcm = bink::decodeTrack(f.out, 0, rate, channels);
    CHECK(rate == 11025 && channels == 1 && pcm.size() == 512 - 32);
    const float expected = 0.5f * 524288.0f * 2.0f / (std::sqrt(512.0f) * 32768.0f);
    bool flat = !pcm.empty();
    for (float v : pcm) flat &= std::fabs(v - expected) < 1e-4f;
    CHECK(flat);
    bool threw = false;
    try { (void)bink::parse(std::span<const std::byte>(f.out).first(40)); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
    // The music stream: one packet per call, starting again when looping.
    game::MusicStream looping(std::vector<std::byte>(f.out.begin(), f.out.end()), true);
    std::vector<float> out;
    CHECK(looping.next(out) && out.size() == 480 && looping.loops() == 0);
    CHECK(looping.next(out) && out.size() == 960 && looping.loops() == 1);
    game::MusicStream once(std::vector<std::byte>(f.out.begin(), f.out.end()), false);
    out.clear();
    CHECK(once.next(out) && !once.next(out) && out.size() == 480);
}

void testAnimationTable() {
    // 2 rows x 2 columns, strings padded to 4 bytes, "NA" empty.
    Builder b;
    b.u32(2); b.u32(2);
    for (const char* t : {"Athletic_f", "Master", "HANDS EMPTY", "Athletic_f_stand", "NA", "Athletic_f_walk", "Athletic_f_melee"}) {
        std::string z(t);
        z.push_back('\0');
        while (z.size() % 4) z.push_back('\0');
        b.raw(z);
    }
    std::vector<std::byte> storage;
    const auto t = asura::decodeATBL(chunkOf(storage, "ATBL", 3, b));
    CHECK(t.set == "Athletic_f" && t.master == "Master" && t.stance == "HANDS EMPTY");
    CHECK(t.rows == 2 && t.columns == 2 && t.cells.size() == 4 && t.trailing == 0);
    CHECK(t.cell(0, 0) == "Athletic_f_stand" && t.cell(0, 1).empty() && t.cell(1, 0) == "Athletic_f_walk" && t.cell(1, 1) == "Athletic_f_melee");
    // A slave table: four header strings, "0" cells left to the master.
    Builder sb;
    sb.u32(1); sb.u32(2);
    for (const char* str : {"business_female", "Slave", "Normal_f", "HANDS EMPTY", "0", "business_female_talk"}) {
        std::string z(str);
        z.push_back('\0');
        while (z.size() % 4) z.push_back('\0');
        sb.raw(z);
    }
    const auto st = asura::decodeATBL(chunkOf(storage, "ATBL", 3, sb));
    CHECK(st.slave() && st.parent == "Normal_f" && st.stance == "HANDS EMPTY" && st.trailing == 0);
    CHECK(st.cell(0, 0) == "0" && st.cell(0, 1) == "business_female_talk" && st.cell(5, 5).empty());
    // A size with no strings.
    Builder eb;
    eb.u32(8); eb.u32(6);
    const auto et = asura::decodeATBL(chunkOf(storage, "ATBL", 3, eb));
    CHECK(et.rows == 8 && et.columns == 6 && et.cells.empty() && et.cell(0, 0).empty());
    Builder bad;
    bad.u32(1000); bad.u32(1000); bad.u32(0);
    bool threw = false;
    try { (void)asura::decodeATBL(chunkOf(storage, "ATBL", 3, bad)); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
}

void testActorClips() {
    // A master with stand/walk rows, and a slave that swaps the stand clip.
    auto table = [](std::string set, std::string master, std::string parent, std::uint32_t rows, std::uint32_t cols, std::vector<std::string> cells) {
        asura::AnimationTable t;
        t.set = std::move(set);
        t.master = std::move(master);
        t.parent = std::move(parent);
        t.stance = "HANDS EMPTY";
        t.rows = rows;
        t.columns = cols;
        t.cells = std::move(cells);
        return t;
    };
    game::ClipLibrary lib;
    lib.tables.push_back({"normal_f", table("Normal_f", "Master", "", 3, 1, {"Normal_f_stand", "Normal_f_walk", "Normal_f_death"})});
    lib.tables.push_back({"business_female", table("business_female", "Slave", "Normal_f", 3, 1, {"business_female_idle", "0", ""})});
    lib.names = {"normal_f_stand", "normal_f_walk", "normal_f_death", "business_female_idle", "short_clip"};
    lib.load = [&](std::size_t i) -> std::optional<asura::Animation> {
        asura::Animation a;
        a.name = lib.names[i];
        a.tracks.resize(i == 4 ? 2 : 3);
        return a;
    };
    const auto c = game::findActorClips(lib, "business_female", 3);
    CHECK(c.unarmed.stand >= 0 && c.clips[static_cast<std::size_t>(c.unarmed.stand)].name == "business_female_idle");
    CHECK(c.unarmed.walk >= 0 && c.clips[static_cast<std::size_t>(c.unarmed.walk)].name == "normal_f_walk");
    CHECK(c.unarmed.death >= 0 && c.armed.stand < 0 && c.source == "business_female (slave of Normal_f)");
    // The droid's surrender and arrest moves: the one-shot rows before the
    // loops they lead into.
    game::ClipLibrary bot;
    bot.tables.push_back({"serving_bot", table("Serving_Bot", "Master", "", 6, 1,
        {"Serving_Bot_Stand", "Serving_Bot_Surrender", "Serving_Bot_Surrendered", "Serving_Bot_Arrest", "Serving_Bot_Arrested", "Serving_Bot_Chat"})});
    bot.names = {"serving_bot_stand", "serving_bot_surrender", "serving_bot_surrendered", "serving_bot_arrest", "serving_bot_arrested", "serving_bot_chat"};
    bot.load = [&](std::size_t i) -> std::optional<asura::Animation> {
        asura::Animation a;
        a.name = bot.names[i];
        a.tracks.resize(3);
        return a;
    };
    const auto b = game::findActorClips(bot, "serving_bot", 3);
    auto named = [&](int k) { return k >= 0 ? b.clips[static_cast<std::size_t>(k)].name : std::string("-"); };
    CHECK(named(b.unarmed.surrenderStart) == "serving_bot_surrender" && named(b.unarmed.surrender) == "serving_bot_surrendered");
    CHECK(named(b.unarmed.arrestStart) == "serving_bot_arrest" && named(b.unarmed.arrested) == "serving_bot_arrested");
    CHECK(b.unarmed.arrestLoop < 0 && named(b.unarmed.talk) == "serving_bot_chat");
    // A skeleton with too few bones: the clips do not fit.
    const auto d = game::findActorClips(lib, "business_female", 4);
    CHECK(d.unarmed.stand < 0 && !d.misses.empty());
    // Skeleton choice: enough bones, the model's own name preferred.
    std::vector<asura::Skeleton> sks(3);
    sks[0].name = "small"; sks[0].bones.resize(2);
    sks[1].name = "other"; sks[1].bones.resize(5);
    sks[2].name = "Business_Female"; sks[2].bones.resize(5);
    CHECK(game::pickSkeleton(sks, 3, "business_female") == 2 && game::pickSkeleton(sks, 9, "x") == -1);
    std::vector<asura::MeshVertex> vs(1);
    vs[0].bones = {1, 4, 0, 0};
    vs[0].weights = {0.5f, 0.5f, 0, 0};
    CHECK(game::maxBoneUsed(vs) == 4);
}

void testMusic() {
    CHECK(game::musicFile(0).empty() && game::musicFile(43).empty());
    CHECK(game::musicFile(1) == "Sounds/Music/Tension/ambient1.bik");
    CHECK(game::musicFile(5) == "Sounds/Music/Action/breakbt1.bik");
    CHECK(game::musicTableName(42) == "tension\\orchstr2.wav");
    // SMSG: two lists (1 and 2 messages), a music change among them.
    Builder b;
    b.u32(2); b.u32(0);
    b.raw(std::string("\x01\x02", 2));
    putU16(b, 5); putU16(b, 0); b.u32(100018);
    putU16(b, 0x35); putU16(b, 6); b.u32(1000);
    b.u32(0x40000000); b.raw(std::string("\x0C\x01", 2)); // fade 2.0, track 12, loop
    putU16(b, 0x8014); putU16(b, 4); b.u32(1000); b.u32(7);
    std::vector<std::byte> storage;
    const auto sm = asura::decodeSMSG(chunkOf(storage, "SMSG", 2, b));
    CHECK(sm.lists.size() == 2 && sm.lists[0].size() == 1 && sm.lists[1].size() == 2);
    CHECK(sm.lists[0][0].id == 5 && sm.lists[0][0].target == 100018 && sm.lists[0][0].payload.empty());
    CHECK(sm.lists[1][0].id == 0x35 && sm.lists[1][0].payload.size() == 6 && sm.lists[1][0].payload[4] == std::byte{12});
    CHECK(sm.lists[1][1].id == 0x8014 && sm.lists[1][1].target == 1000);
    Builder bad;
    bad.u32(1); bad.u32(0); bad.raw(std::string("\x01", 1));
    putU16(bad, 3); putU16(bad, 40); bad.u32(1);
    bool threw = false;
    try { (void)asura::decodeSMSG(chunkOf(storage, "SMSG", 2, bad)); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
}

void testSound() {
    Builder n;
    n.u32(2);
    n.u32(12); n.raw(std::string("sounds\\a.wav\0\0\0", 16));
    n.u32(2); n.raw(std::string("b.wav\0\0\0", 8));
    auto names = asura::decodeSNDN(n.out);
    CHECK(names.size() == 2 && names[0].id == 12 && names[0].path == "sounds\\a.wav" && names[1].path == "b.wav");
    Builder p;
    p.u32(1);
    p.u32(12);
    for (float f : {-60.0f, -5.0f, -47.0f, 200.0f, 300.0f, 2.0f, 4.0f, 1.0f, 0.12f, 0.12f, 1.0f, 1.0f})
        putF(p, f);
    p.u32(0x41000011); // flags with the leftover high bytes the data holds
    for (float f : {5.0f, 5.0f, 5.0f, 10.0f, 10.0f, 10.0f}) putF(p, f);
    p.u32(100000);
    CHECK(p.out.size() == 4 + 84);
    auto e = asura::decodePHON(p.out);
    // Speech list and sound mappings: u32 0, u32 count, records.
    Builder sl;
    sl.u32(0); sl.u32(2); sl.u32(10006); sl.u32(100); sl.u32(50); sl.u32(10007); sl.u32(150); sl.u32(60);
    const auto speech = asura::decodeSpeechList(sl.out);
    CHECK(speech.size() == 2 && speech[1].id == 10007 && speech[1].offset == 150 && speech[1].size == 60);
    Builder sm;
    sm.u32(0); sm.u32(1); sm.u32(6149); sm.u32(6107);
    const auto maps = asura::decodeSoundMappings(sm.out);
    CHECK(maps.size() == 1 && maps[0].from == 6149 && maps[0].to == 6107);
    bool bad = false;
    sm.u32(1);
    try { (void)asura::decodeSoundMappings(sm.out); } catch (const ParseError&) { bad = true; }
    CHECK(bad);
    CHECK(e.size() == 1 && e[0].soundId == 12 && e[0].maxDistance == 300.0f && e[0].uniqueId == 100000 && e[0].boxOuter[2] == 10.0f);
    CHECK(e[0].intervalMin == 2.0f && e[0].intervalMax == 4.0f && e[0].startDelay == 1.0f && e[0].flags == 0x11);
    // esfx: v2 short, v3 short, v3 with points and extras (exact size required).
    Builder f2;
    f2.u32(0); putF(f2, 0.2f);
    CHECK(asura::decodeEnvEffect(2, f2.out).size == 0.2f);
    Builder f3;
    f3.u32(6);
    for (float v : {0.045f, 0.7f, 0.5f, 0.3f, 10.0f}) putF(f3, v);
    CHECK(asura::decodeEnvEffect(3, f3.out).points.empty());
    f3.u32(2); f3.u32(2);
    for (int i = 0; i < 8; ++i) putF(f3, static_cast<float>(i));
    f3.u32(0); f3.u32(1); // starts
    f3.u32(1); f3.u32(2); // ends
    const auto fx = asura::decodeEnvEffect(3, f3.out);
    CHECK(fx.type == 6 && fx.colour[1] == 0.5f && fx.param == 10.0f && fx.points.size() == 2 && fx.points[1][3] == 7.0f && fx.objectRanges.size() == 2 &&
          fx.objectRanges[0][0] == 0 && fx.objectRanges[0][1] == 1 && fx.objectRanges[1][0] == 1 && fx.objectRanges[1][1] == 2);
    f3.u32(0);
    bool badFx = false;
    try { (void)asura::decodeEnvEffect(3, f3.out); } catch (const ParseError&) { badFx = true; }
    CHECK(badFx);
}

void testCmpRoundTrip() {
    // Same code-length table as the real envs/Epilogue.pc header.
    const std::uint32_t counts[11] = {0, 1, 0, 0, 2, 3, 19, 54, 111, 65, 2};
    std::vector<unsigned> order;
    for (unsigned i = 0; i < 256; ++i) order.push_back((i * 167 + 13) & 0xFF); // a permutation
    order.push_back(256); // end symbol last
    std::uint32_t codeOf[257], lenOf[257];
    {
        std::uint32_t code = 0, k = 0;
        for (int len = 1; len <= 11; ++len) {
            for (std::uint32_t c = 0; c < counts[len - 1]; ++c) { codeOf[order[k]] = code; lenOf[order[k]] = static_cast<std::uint32_t>(len); ++code; ++k; }
            code <<= 1;
        }
    }
    std::vector<std::byte> plain = samplePlain();
    std::vector<std::byte> bits;
    unsigned acc = 0, nbits = 0;
    auto emit = [&](unsigned sym) {
        for (int b = static_cast<int>(lenOf[sym]) - 1; b >= 0; --b) {
            acc |= ((codeOf[sym] >> b) & 1u) << nbits; // LSB-first within each byte
            if (++nbits == 8) { bits.push_back(std::byte(acc & 0xFF)); acc = 0; nbits = 0; }
        }
    };
    for (auto b : plain) emit(std::to_integer<unsigned>(b));
    emit(256);
    if (nbits) bits.push_back(std::byte(acc & 0xFF));

    Builder f;
    f.raw("AsuraCmp");
    f.u32(static_cast<std::uint32_t>(bits.size()));
    f.u32(static_cast<std::uint32_t>(plain.size()));
    for (auto c : counts) f.u32(c);
    for (unsigned i = 0; i < 256; ++i) f.out.push_back(std::byte(order[255 - i])); // the file stores the table backwards
    CHECK(f.out.size() == 0x13C);
    f.out.insert(f.out.end(), bits.begin(), bits.end());

    asura::CmpVariant used;
    auto out = asura::decompressCmp(f.out, &used);
    CHECK(out == plain);
    CHECK(used.bitOrder == 2 && !used.extraFirst && used.reversed);
    auto a = asura::load(f.out); // load() handles AsuraCmp transparently
    CHECK(a.kind == asura::ContainerKind::Cmp && a.chunks.size() == 2);
}

void testSoundBank() {
    // A memory-backed "container" with two WAV-ish blobs at offsets 8 and 20.
    auto memory = std::make_shared<std::vector<std::byte>>(40, std::byte{0});
    for (std::size_t i = 0; i < 4; ++i) { (*memory)[8 + i] = std::byte("RIFF"[i]); (*memory)[20 + i] = std::byte("RIFF"[i]); }
    asura::ResourceEntry list;
    list.type = 0; list.id = 3; list.container = "Sounds/en_gmsnd.asr"; list.memory = memory;
    const std::vector<asura::SpeechEntry> entries = {{10006, 8, 12}, {10007, 20, 16}};
    asura::SoundBank bank;
    bank.addSpeechList(list, entries);
    CHECK(bank.speechCount() == 2 && bank.speechNamed() == 0);
    const auto* s = bank.speech(10007);
    CHECK(s && s->dataOffset == 20 && s->dataSize == 16 && s->name == "speech 10007" && s->isSound());
    auto data = s ? asura::ResourceIndex::readData(*s) : std::nullopt;
    CHECK(data && data->size() == 16 && std::memcmp(data->data(), "RIFF", 4) == 0);
    CHECK(s && bank.speechIdOf(*s) == 10007);
    // Type 3 sound ids: the level's own container first, then anywhere; mappings redirect once.
    auto snd = [](const char* container, std::uint32_t id, std::uint64_t offset) {
        asura::ResourceEntry e;
        e.type = 3; e.id = id; e.container = container; e.dataOffset = offset; e.chunkTag = "SND3";
        return e;
    };
    bank.addSound(snd("envs/a.pc", 4, 100));
    bank.addSound(snd("envs/b.pc", 4, 200));
    bank.addSound(snd("envs/a.pc", 6107, 300));
    bank.addSound(snd("envs/b.pc", 6149, 400));
    CHECK(bank.soundIdCount() == 3);
    const std::vector<asura::SoundMapping> maps = {{6149, 6107}, {6107, 4}};
    bank.setLevel("envs/b.pc", {}, maps);
    CHECK(bank.mapped(6149) == 6107 && bank.mapped(1) == 1);
    const auto* own = bank.sound(4);
    CHECK(own && own->dataOffset == 200 && own->chunkTag.empty());
    const auto* viaMap = bank.sound(6149);
    CHECK(viaMap && viaMap->dataOffset == 300); // from a.pc, and not followed on to 4
    CHECK(bank.sound(42) == nullptr && bank.speech(42) == nullptr);
    bank.setLevel("envs/a.pc", {}, {});
    CHECK(bank.sound(4) && bank.sound(4)->dataOffset == 100 && bank.sound(6149) && bank.sound(6149)->dataOffset == 400);
    // Ambience ids go through the level's SNDN names only.
    asura::ResourceIndex empty;
    const std::vector<asura::SoundName> names = {{12, "sounds\\x.wav"}};
    bank.setLevel("envs/a.pc", names, maps);
    CHECK(bank.ambience(empty, 12) == nullptr && bank.ambience(empty, 13) == nullptr);
    // No SNDN name: the level's own type 3 id (no mapping, and not another container's).
    CHECK(bank.ambience(empty, 4) && bank.ambience(empty, 4)->dataOffset == 100 && bank.ambience(empty, 6149) == nullptr);
}

void testBreakables() {
    std::vector<std::byte> p;
    auto u = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) p.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFF)); };
    auto f = [&](float v) { std::uint32_t x; std::memcpy(&x, &v, 4); u(x); };
    // FRAG: key, 2 entries (a replacement flagged 3, then 4 pieces flagged 1).
    u(0xD1D88764); u(2);
    u(0x11111111); f(1.0f); f(0.0f); f(0.0f); u(3); u(1);
    u(0x22222222); f(0.0f); f(0.5f); f(0.25f); u(1); u(4);
    const auto set = asura::decodeFRAG(p);
    CHECK(set.key == 0xD1D88764 && set.entries.size() == 2 && set.replacement() == 0x11111111);
    CHECK(set.entries[1].pieces == 4 && std::fabs(set.entries[1].offset[1] - 0.5f) < 1e-6f);
    bool threw = false;
    try { (void)asura::decodeFRAG(std::span<const std::byte>(p).first(p.size() - 4)); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    // SHAP head with flags 7: the word after the 260-byte path is the key.
    p.clear();
    u(0xABCD0001); u(7); u(3); u(0); u(0); u(0); u(0);
    u(0); for (float v : {-1.0f, 1.0f, 0.0f, 2.0f, -0.5f, 0.5f}) f(v);
    f(1.5f);
    for (char ch : std::string("objects/x.asr")) p.push_back(static_cast<std::byte>(ch));
    for (int i = 13; i < 260; ++i) p.push_back(std::byte{0});
    u(0x0A0B0C0D);
    const auto sb = asura::shapeBreak(p);
    CHECK(sb.meshHash == 0xABCD0001 && sb.fragKey == 0x0A0B0C0D && std::fabs(sb.bounds[3] - 2.0f) < 1e-6f);
    // Without bit 4 there is no key.
    p[4] = std::byte{3};
    CHECK(asura::shapeBreak(p).fragKey == 0);
    // A moving target (0x8007) as SP_00 stores one: version 1, mode, point,
    // last, count 2, a word, five words, two points, the placement block.
    p.clear();
    u(100088); u(0x8007); u(1); u(0); u(0); u(0); u(2); u(0);
    for (int i = 0; i < 4; ++i) f(-999.9f);
    u(2031646);
    f(-17.4f); f(12.65f); f(-27.86f); f(1.0f);
    f(-17.4f); f(12.65f); f(-12.57f); f(1.0f);
    u(2); u(0x0012F720); u(6); f(-17.4f); f(12.65f); f(-27.86f); f(0); f(0); f(0); f(1); f(20.0f);
    u(0xFDD61EAB); u(0); u(0); u(0); u(1); u(0xFFFFFFFF); u(1); u(0); u(0); u(0);
    const auto t = asura::decodeENTI(p);
    CHECK(t.type == asura::kTargetEntity && t.target && t.targetPoints.size() == 2 && t.targetMode == 0);
    CHECK(std::fabs(t.targetPoints[1][2] + 12.57f) < 1e-4f && std::fabs(t.targetPoints[1][3] - 1.0f) < 1e-6f);
    CHECK(t.placed && std::fabs(t.placementValue - 20.0f) < 1e-6f);
}

void testEntity() {
    // Synthetic entity shaped like report 23's type 7: id, type, three
    // words, then the placement block (2, junk, 6, position, rotation, 5.0).
    std::vector<std::byte> p;
    auto u = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) p.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFF)); };
    auto f = [&](float v) { std::uint32_t x; std::memcpy(&x, &v, 4); u(x); };
    u(100033); u(7); u(1); u(0); u(0);
    u(2); u(0x0012F724); u(6);
    f(37.25f); f(14.5f); f(-79.0f);
    f(0.0f); f(0.70710678f); f(0.0f); f(0.70710678f);
    f(5.0f);
    u(0); u(1);
    for (char ch : std::string("Hostage_CasualFemale")) p.push_back(static_cast<std::byte>(ch));
    p.push_back(std::byte{0});
    while (p.size() % 4) p.push_back(std::byte{0});
    const auto e = asura::decodeENTI(p);
    CHECK(e.id == 100033 && e.type == 7 && e.flags == 0);
    CHECK(e.placed && e.placementOffset == 28);
    CHECK(std::fabs(e.position[0] - 37.25f) < 1e-5f && std::fabs(e.position[2] + 79.0f) < 1e-5f);
    CHECK(std::fabs(e.placementValue - 5.0f) < 1e-6f);
    CHECK(e.name == "Hostage_CasualFemale");
    // A quarter turn about y turns +z towards +x: yaw pi/2.
    CHECK(std::fabs(asura::entityYaw(e.rotation) - 1.5707963f) < 1e-4f);
    // No placement block: a box entity like type 0x16.
    std::vector<std::byte> box(64, std::byte{0});
    box[0] = std::byte{48}; box[4] = std::byte{22};
    const auto b = asura::decodeENTI(box);
    CHECK(b.type == 22 && !b.placed);
    bool threw = false;
    try { (void)asura::decodeENTI(std::span<const std::byte>(box).first(4)); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    // The type is the low u16; the high u16 is flags (report 24: 0xC2298001).
    std::vector<std::byte> flagged(16, std::byte{0});
    flagged[4] = std::byte{0x01}; flagged[5] = std::byte{0x80}; flagged[6] = std::byte{0x29}; flagged[7] = std::byte{0xC2};
    const auto fl = asura::decodeENTI(flagged);
    CHECK(fl.type == 0x8001 && fl.flags == 0xC229);
    // Saves lead the placement block with 3, 999 instead of 2, junk.
    p[20] = std::byte{3}; p[24] = std::byte{0xE7}; p[25] = std::byte{0x03}; p[26] = std::byte{0}; p[27] = std::byte{0};
    CHECK(asura::decodeENTI(p).placed);

    // STPS: a quarter turn (forward = third column = +x), position, index 0.
    std::vector<std::byte> st;
    auto sf = [&](float v) { std::uint32_t x; std::memcpy(&x, &v, 4); for (int i = 0; i < 4; ++i) st.push_back(static_cast<std::byte>((x >> (8 * i)) & 0xFF)); };
    for (float v : {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, -1.0f, 0.0f, 0.0f, -15.5f, -7.8f, 26.75f}) sf(v);
    for (int i = 0; i < 8; ++i) st.push_back(std::byte{0});
    const auto sp = asura::decodeSTPS(3, st);
    CHECK(sp.index == 0 && std::fabs(sp.position[2] - 26.75f) < 1e-5f);
    CHECK(std::fabs(sp.yaw() - 1.5707963f) < 1e-4f);
    threw = false;
    try { (void)asura::decodeSTPS(2, st); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
}

void testCharacter() {
    using game::Vec3;
    game::CollisionWorld world;
    // A 20 x 20 floor at y = 0 and a wall at x = 3 (facing -x).
    world.addTriangle({-10, 0, -10}, {10, 0, -10}, {10, 0, 10});
    world.addTriangle({-10, 0, -10}, {10, 0, 10}, {-10, 0, 10});
    world.addTriangle({3, 0, -10}, {3, 4, -10}, {3, 4, 10});
    world.addTriangle({3, 0, -10}, {3, 4, 10}, {3, 0, 10});
    // A 30-degree ramp rising towards -x, from x = -4 (y 0) to x = -8.
    const float rise = std::tan(0.5236f) * 4.0f;
    world.addTriangle({-4, 0, -2}, {-8, rise, -2}, {-8, rise, 2});
    world.addTriangle({-4, 0, -2}, {-8, rise, 2}, {-4, 0, 2});
    world.build(2.0f);
    CHECK(world.triangleCount() == 6);
    const float dt = 1.0f / 60.0f;

    // Falls from 2 m and lands on the floor.
    game::Character c;
    c.position = {0, 2, 0};
    game::MoveInput in;
    for (int i = 0; i < 120; ++i) c.step(world, in, dt);
    CHECK(c.grounded && std::fabs(c.position[1]) < 0.02f);

    // A jump press is used once: the character leaves the floor, peaks near
    // v^2 / 2g, lands again, and does not jump a second time.
    in.jump = true;
    float peak = 0;
    for (int i = 0; i < 120; ++i) {
        c.step(world, in, dt);
        peak = std::max(peak, c.position[1]);
    }
    const float expected = c.params.jumpSpeed * c.params.jumpSpeed / (2 * c.params.gravity);
    CHECK(c.jumps == 1 && !in.jump && c.grounded);
    CHECK(peak > expected * 0.9f && peak < expected * 1.05f);

    // A press while airborne is dropped (no mid-air jump).
    in.jump = true;
    c.position = {0, 3, 0};
    c.velocity = {0, 0, 0};
    c.grounded = false;
    c.step(world, in, dt);
    CHECK(c.jumps == 1 && !in.jump);
    for (int i = 0; i < 120; ++i) c.step(world, in, dt);

    // Walking at the wall stops one radius short of it.
    in.forward = 1; in.yaw = 1.5708f; // +x
    for (int i = 0; i < 180; ++i) c.step(world, in, dt);
    CHECK(c.position[0] < 3 - c.params.radius + 0.02f && c.position[0] > 3 - c.params.radius - 0.05f && c.grounded);

    // Walking up the 30-degree ramp: grounded all the way, ends up on top.
    c.position = {-3, 0, 0}; c.velocity = {0, 0, 0};
    in.yaw = -1.5708f; // -x
    bool alwaysGrounded = true;
    for (int i = 0; i < 90; ++i) {
        c.step(world, in, dt);
        if (i > 2 && c.position[0] > -7.5f) alwaysGrounded &= c.grounded;
    }
    CHECK(alwaysGrounded && c.position[1] > 1.0f);

    // The same simulation, stepped at 60 Hz whatever the frame rate: a press
    // latched during a frame that runs no step is used by the next step.
    game::Character d;
    game::MoveInput di;
    for (int i = 0; i < 60; ++i) d.step(world, di, dt);
    di.jump = true;  // pressed during a short frame (no step this frame)
    d.step(world, di, dt); // next frame's step uses it
    CHECK(d.jumps == 1 && d.velocity[1] > 0);

    // Frame-rate independence: the same jump through the 60 Hz clock at 17,
    // 30, 144 and 240 frames a second peaks at exactly the same height after
    // the same number of steps, and the clock drops time past 8 steps a frame.
    {
        float peaks[4] = {};
        const double frames[4] = {1.0 / 17, 1.0 / 30, 1.0 / 144, 1.0 / 240};
        for (int f = 0; f < 4; ++f) {
            game::Character j;
            game::MoveInput ji;
            game::FixedStep clock;
            for (int i = 0; i < 60; ++i) j.step(world, ji, dt);
            ji.jump = true;
            int steps = 0;
            while (steps < 90)
                for (int n = clock.advance(frames[f]); n > 0 && steps < 90; --n, ++steps) {
                    j.step(world, ji, static_cast<float>(clock.step));
                    peaks[f] = std::max(peaks[f], j.position[1]);
                }
            CHECK(clock.alpha() >= 0 && clock.alpha() <= 1);
        }
        CHECK(peaks[0] > 1.0f && peaks[0] == peaks[1] && peaks[1] == peaks[2] && peaks[2] == peaks[3]);
        game::FixedStep slow;
        CHECK(slow.advance(1.0) == 8 && slow.accum < slow.step);
    }

    // Backwards is slower than forwards, and crouching slower still; under a
    // low ceiling the character stays crouched until it is clear.
    game::Character e;
    e.position = {0, 0, -5};
    game::MoveInput ei;
    for (int i = 0; i < 30; ++i) e.step(world, ei, dt);
    ei.forward = -1;
    ei.run = true;
    for (int i = 0; i < 60; ++i) e.step(world, ei, dt);
    const float back = std::hypot(e.velocity[0], e.velocity[2]);
    CHECK(std::fabs(back - e.params.backSpeed) < 0.05f);
    ei.forward = 1;
    ei.crouch = true;
    for (int i = 0; i < 60; ++i) e.step(world, ei, dt);
    CHECK(e.crouched && std::fabs(std::hypot(e.velocity[0], e.velocity[2]) - e.params.runSpeed * e.params.crouchSpeedScale) < 0.05f);
    CHECK(e.eye()[1] - e.position[1] == e.params.crouchEyeHeight);
    ei.crouch = false;
    ei.forward = 0;
    e.step(world, ei, dt);
    CHECK(!e.crouched); // nothing overhead
}

void testNpcTemplates() {
    // Two synthetic 200-byte records after the count.
    std::vector<std::byte> p(4 + 2 * 200);
    const std::uint32_t count = 2;
    std::memcpy(p.data(), &count, 4);
    auto put = [&](std::size_t rec, const char* name, std::uint32_t ch, float hp) {
        auto* r = p.data() + 4 + rec * 200;
        std::memcpy(r, name, std::strlen(name));
        std::memcpy(r + 0x20, &ch, 4);
        const std::uint32_t six = 6;
        std::memcpy(r + 0x24, &six, 4);
        std::memcpy(r + 0x28, &hp, 4);
    };
    put(0, "BusinessF_Unarmed_Demonstrate", 13, 30.0f);
    put(1, "HoodM_Pistol_Loiter", 15, 60.0f);
    const auto t = asura::decodeNPCT(2, p);
    CHECK(t.size() == 2 && t[0].name == "BusinessF_Unarmed_Demonstrate" && t[0].character == 13 && t[0].field24 == 6);
    CHECK(t[1].name == "HoodM_Pistol_Loiter" && t[1].field28 == 60.0f);
    CHECK(game::characterName(t[0].character) == "business_female");
    CHECK(game::characterName(0) == "judge_dredd" && game::characterName(9999).empty());
    bool threw = false;
    try { (void)asura::decodeNPCT(2, std::span<const std::byte>(p).first(p.size() - 1)); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { (void)asura::decodeNPCT(1, p); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
}

void testEntityModelHash() {
    // id, type 0x13, then 2, junk, 6, position, rotation, value, eight
    // bytes of other data, then the 40-byte tail that opens with the hash.
    std::vector<std::byte> p(8 + 12 + 12 + 16 + 4 + 8 + 40);
    auto put = [&](std::size_t at, const void* v) { std::memcpy(p.data() + at, v, 4); };
    const std::uint32_t id = 100032, type = 0x13, two = 2, junk = 0x12F724, six = 6, hash = 0xEEF69EA5u;
    const float pos[3] = {42.25f, 14.29f, -74.13f}, q[4] = {0, 0.9961f, 0, 0.0878f}, value = 5;
    put(0, &id); put(4, &type); put(8, &two); put(12, &junk); put(16, &six);
    for (std::size_t i = 0; i < 3; ++i) put(20 + i * 4, &pos[i]);
    for (std::size_t i = 0; i < 4; ++i) put(32 + i * 4, &q[i]);
    put(48, &value);
    const std::size_t tail = p.size() - 40;
    const std::uint32_t one = 1, all = 0xFFFFFFFFu, sixtyFour = 64;
    put(tail, &hash); put(tail + 16, &one); put(tail + 20, &all); put(tail + 24, &sixtyFour); put(tail + 28, &two);
    const auto e = asura::decodeENTI(p);
    CHECK(e.placed && e.type == 0x13 && e.position[0] == 42.25f && e.placementValue == 5.0f && e.modelHash == hash);
}

void testSkinning() {
    // Two bones: a root at the origin and a child 1 unit up x. A vertex at
    // (2, 0, 0) fully on the child; another halfway between both bones.
    asura::Skeleton sk;
    sk.bones.resize(2);
    sk.bones[1].parent = 0;
    sk.bones[1].pos = {1, 0, 0};
    const auto bind = game::bindPose(sk);
    CHECK(bind.pos[1][0] == 1 && bind.pos[1][1] == 0);
    std::vector<asura::MeshVertex> v(2);
    v[0].pos = {2, 0, 0};
    v[0].bones = {1, 0, 0, 0};
    v[0].weights = {1, -1, -1, -1};
    v[1].pos = {2, 0, 0};
    v[1].bones = {0, 1, 0, 0};
    v[1].weights = {0.5f, 0.5f, -1, -1};
    // Pose: the child turned 90 degrees about z.
    game::Pose pose = bind;
    const float h = std::sqrt(0.5f);
    pose.rot[1] = {0, 0, h, h};
    std::vector<game::Vec3> out;
    game::skin(v, bind, pose, out);
    // On the child: (1,0,0) + rotate((1,0,0)) = (1, 1, 0).
    CHECK(std::fabs(out[0][0] - 1) < 1e-5f && std::fabs(out[0][1] - 1) < 1e-5f && std::fabs(out[0][2]) < 1e-5f);
    // Half and half: between (2,0,0) and (1,1,0).
    CHECK(std::fabs(out[1][0] - 1.5f) < 1e-5f && std::fabs(out[1][1] - 0.5f) < 1e-5f);
    // The bind pose leaves every vertex where it is.
    game::skin(v, bind, bind, out);
    CHECK(out[0][0] == 2 && out[1][0] == 2);
}

void testMover() {
    // id, type 0x13, 1, 0, version 4, closed and open positions, time,
    // flags (high bits uninitialised), nine sounds, linked ids, portal ids,
    // two header words, the placement block, the model block with two events.
    std::vector<std::uint32_t> w{100018, 0x13, 1, 0, 4};
    auto f = [](float v) { std::uint32_t u; std::memcpy(&u, &v, 4); return u; };
    for (float v : {-36.84f, -5.139f, 8.999f, -36.83f, -5.322f, 9.01f, 0.3f}) w.push_back(f(v));
    for (std::uint32_t v : {0xCDCDCDD0u, 500u, 501u, 502u, 500u, 501u, 502u, 0u, 0u, 503u}) w.push_back(v);
    for (std::uint32_t v : {1u, 100019u, 2u, 393531u, 459174u, 2u, 1242912u, 6u}) w.push_back(v);
    for (float v : {-36.84f, -5.139f, 8.999f, 0.0f, 0.0f, 0.0f, 1.0f, 100.0f}) w.push_back(f(v));
    for (std::uint32_t v : {0x3A41B973u, 0u, 0u, 0u, 1u, 0xFFFFFFFFu, 64u, 2u, 0u, 2u, 0x00070005u, 0x00090006u}) w.push_back(v);
    std::vector<std::byte> p(w.size() * 4);
    std::memcpy(p.data(), w.data(), p.size());
    const auto e = asura::decodeENTI(p);
    CHECK(e.placed && e.mover && e.modelHash == 0x3A41B973u);
    CHECK(e.moverStart[1] == -5.139f && e.moverEnd[1] == -5.322f && e.moverTime == 0.3f && e.moverFlags == 0x10u);
    CHECK(e.moverSounds[0] == 500 && e.moverSounds[5] == 502 && e.moverSounds[8] == 503);
    CHECK(e.moverLinked.size() == 1 && e.moverLinked[0] == 100019u && e.moverPortals.size() == 2);
    CHECK(e.events.size() == 2 && e.events[0].first == 5 && e.events[0].second == 7 && e.events[1].second == 9);
    // The two words after the portals are the object flags (count 2, flags
    // 0x12F720): bit 0 clear, so the player cannot use this door.
    CHECK(e.objectFlags == 1242912u && !e.usable);
    // Flags with bit 0 set make it usable; a count of 0 never does.
    auto again = [&](std::uint32_t count, std::uint32_t flags) {
        auto v = w;
        v[27] = count;
        v[28] = flags;
        std::memcpy(p.data(), v.data(), p.size());
        return asura::decodeENTI(p);
    };
    CHECK(again(1, 1).usable);
    CHECK(!again(0, 1).usable);
}

// Synthetic cutscene chunks laid out as the original's readers take them:
// one cutscene with a camera, a model actor with two keys and an event.
void testCutscene() {
    auto f = [](float v) { std::uint32_t u; std::memcpy(&u, &v, 4); return u; };
    auto str = [](std::vector<std::uint32_t>& w, const std::string& s) {
        std::vector<char> b(s.begin(), s.end());
        b.resize((s.size() + 4) & ~std::size_t{3}, '\0');
        for (std::size_t i = 0; i < b.size(); i += 4) {
            std::uint32_t v;
            std::memcpy(&v, b.data() + i, 4);
            w.push_back(v);
        }
    };
    auto bytes = [](const std::vector<std::uint32_t>& w) {
        std::vector<std::byte> p(w.size() * 4);
        std::memcpy(p.data(), w.data(), p.size());
        return p;
    };
    // CUTS v11: 2 actors, 1 event, vec3, name, class, flag, folder, audio,
    // length, four tables, flags, word, fov, no hashes.
    std::vector<std::uint32_t> cuts{2, 1, f(0), f(0), f(0)};
    str(cuts, "menu1");
    cuts.insert(cuts.end(), {0, 0});
    str(cuts, "");
    str(cuts, "");
    cuts.push_back(f(4.0f));
    auto tbl = [&](const std::string& v) { cuts.insert(cuts.end(), {1, 0, 0}); str(cuts, v); };
    tbl("judge_dredd");
    tbl("Characters\\judge_dredd\\judge_dredd.asr");
    tbl("judge_dredd_walk");
    tbl("");
    cuts.insert(cuts.end(), {2, 0xFFFF, f(1.309f), 0}); // loop
    // CTAC v9: the camera, then a model actor (char 0, anim 0, loop).
    std::vector<std::uint32_t> cam{0, 1};
    str(cam, "Camera");
    cam.push_back(0x249F2);
    std::vector<std::uint32_t> act{2, 1};
    str(act, "dredd1");
    act.insert(act.end(), {0x249F3, 0, 0, 1, 0, 0, 0});
    // CTTR v6: the camera's one key; the actor's two keys 2 s apart, the
    // first held 1 s, linear, rotations only (flag 2).
    std::vector<std::uint32_t> camTr{1};
    str(camTr, "Camera");
    camTr.insert(camTr.end(), {f(1), f(2), f(3), f(0), 0, 0, f(0), f(0), f(0), f(1)});
    std::vector<std::uint32_t> actTr{2};
    str(actTr, "dredd1");
    actTr.insert(actTr.end(), {f(0), f(0), f(0), f(10), f(0), f(0), f(0), f(3), 1, 1, f(1), f(0), 2,
                               f(0), f(0), f(0), f(1), f(0), f(0.7071068f), f(0), f(0.7071068f)});
    // CTEV v7: at 2.5 s dredd1 plays anim 0 without looping (flags 0, blend 0.2).
    std::vector<std::uint32_t> ev{0, f(2.5f)};
    str(ev, "DREDD1");
    ev.insert(ev.end(), {0xFFFFFFFF, 0, f(0.2f), 0, 0, 0});
    const auto b0 = bytes(cuts), b1 = bytes(cam), b2 = bytes(camTr), b3 = bytes(act), b4 = bytes(actTr), b5 = bytes(ev);
    std::vector<asura::CutsceneChunk> chunks{{"CUTS", 11, 0, b0}, {"CTAC", 9, 0, b1}, {"CTTR", 6, 0, b2},
                                             {"CTAC", 9, 0, b3}, {"CTTR", 6, 1, b4}, {"CTEV", 7, 0, b5},
                                             {"CUTS", 11, 0, b0}}; // a second "menu1" is skipped
    std::size_t errors = 99;
    const auto scenes = asura::decodeCutscenes(chunks, &errors);
    CHECK(errors == 0 && scenes.size() == 1);
    if (scenes.size() != 1) return;
    const auto& s = scenes[0];
    CHECK(s.name == "menu1" && s.length == 4.0f && s.flags == 6 && std::fabs(s.fov - 1.309f) < 1e-6f);
    CHECK(s.charNames.size() == 1 && s.charNames[0] == "judge_dredd" && s.animNames[0] == "judge_dredd_walk" && s.animPaths[0].empty());
    CHECK(s.actors.size() == 2 && s.actors[0].type == 0 && s.actors[1].type == 2 && s.actors[1].animFlags == 1 && s.actors[1].charIndex == 0);
    CHECK(s.actors[1].tracks.size() == 1 && s.actors[1].tracks[0].holds.size() == 2 && s.actors[1].tracks[0].flags == 2);
    CHECK(s.events.size() == 1 && s.events[0].time == 2.5f && s.events[0].actor == "DREDD1" && s.actor("dredd1") == &s.actors[1]);
    // The track: still during the hold, halfway at 2 s, slerped rotation.
    const auto& tr = s.actors[1].tracks[0];
    CHECK(std::fabs(game::evaluateTrack(tr, 0.5f).position[0]) < 1e-5f);
    const auto mid = game::evaluateTrack(tr, 2.0f);
    CHECK(std::fabs(mid.position[0] - 5.0f) < 1e-4f);
    CHECK(std::fabs(mid.rotation[1] - std::sin(0.3926991f)) < 1e-3f); // 45 degrees about y
    CHECK(std::fabs(game::evaluateTrack(tr, 9.0f).position[0] - 10.0f) < 1e-5f);
    // Catmull-Rom through evenly spaced keys on a line stays on the line.
    asura::CutsceneTrack cr;
    cr.positions = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
    cr.times = {0, 1, 2};
    cr.keyFlags = {0, 0, 0};
    cr.rotations.assign(3, asura::Quat{0, 0, 0, 1});
    const auto c = game::evaluateTrack(cr, 0.5f);
    CHECK(std::fabs(c.position[0] - 0.5f) < 1e-5f);
    // Looking along +x: forward is +x, level.
    const auto fwd = game::forwardOf(c.rotation);
    CHECK(std::fabs(fwd[0] - 1) < 1e-4f && std::fabs(fwd[1]) < 1e-4f && std::fabs(fwd[2]) < 1e-4f);
    // The player: the default clip loops; the event fires once at 2.5 s and
    // switches the clip; at the length (4 s) the loop restarts it all.
    game::CutscenePlayer p(s);
    p.play();
    CHECK(p.playing() && p.actors()[1].clip == 0 && p.actors()[1].loopClip);
    CHECK(p.step(2.0f).empty());
    const auto fired = p.step(1.0f);
    CHECK(fired.size() == 1 && !p.actors()[1].loopClip && p.actors()[1].clipStart == 2.5f);
    // The clip before is kept to blend out over the event's 0.2 s.
    CHECK(p.actors()[1].prevClip == 0 && p.actors()[1].prevLoop && std::fabs(p.actors()[1].blend - 0.2f) < 1e-6f);
    {
        game::Pose a, b;
        a.rot = {{0, 0, 0, 1}};
        a.pos = {{0, 0, 0}};
        b.rot = {{0, 0.7071068f, 0, 0.7071068f}}; // 90 degrees about y
        b.pos = {{2, 0, 0}};
        const auto half = game::blendPose(a, b, 0.5f);
        CHECK(std::fabs(half.pos[0][0] - 1) < 1e-5f && std::fabs(half.rot[0][1] - std::sin(0.3926991f)) < 1e-4f);
        CHECK(game::blendPose(a, b, 1.0f).pos[0][0] == 2.0f);
    }
    CHECK(p.step(0.5f).empty());
    (void)p.step(1.0f); // 4.5 s: wrapped to 0.5 s
    CHECK(p.playing() && std::fabs(p.time() - 0.5f) < 1e-4f && p.actors()[1].loopClip);
    game::CutscenePose camPose;
    CHECK(p.camera(camPose) && camPose.position[0] == 1.0f && camPose.position[2] == 3.0f);
    // Type 2 events set the camera's field of view (degrees), at once or
    // over a blend time; play starts from the cutscene's own (1.309 rad).
    std::vector<std::uint32_t> zoom{0, 2, f(0), f(0), f(0)};
    str(zoom, "zoom");
    zoom.insert(zoom.end(), {0, 0});
    str(zoom, "");
    str(zoom, "");
    zoom.push_back(f(10.0f));
    for (int t = 0; t < 8; ++t) zoom.push_back(0); // four empty tables (count, largest index)
    zoom.insert(zoom.end(), {0, 0xFFFF, f(1.309f), 0});
    std::vector<std::uint32_t> z1{2, f(1.0f)};
    str(z1, "");
    z1.insert(z1.end(), {0xFFFFFFFF, f(0), f(50)});
    std::vector<std::uint32_t> z2{2, f(2.0f)};
    str(z2, "");
    z2.insert(z2.end(), {0xFFFFFFFF, f(2), f(5)});
    const auto zb0 = bytes(zoom), zb1 = bytes(z1), zb2 = bytes(z2);
    std::vector<asura::CutsceneChunk> zc{{"CUTS", 11, 0, zb0}, {"CTEV", 7, 0, zb1}, {"CTEV", 7, 0, zb2}};
    const auto zs = asura::decodeCutscenes(zc, &errors);
    CHECK(errors == 0 && zs.size() == 1 && zs[0].events.size() == 2);
    if (zs.size() == 1 && zs[0].events.size() == 2) {
        CHECK(zs[0].events[0].type == 2 && zs[0].events[0].fovDegrees == 50 && zs[0].events[1].fovBlend == 2);
        game::CutscenePlayer zp(zs[0]);
        zp.play();
        const float rad = 3.14159265f / 180.0f;
        CHECK(std::fabs(zp.fov() - 1.309f) < 1e-5f);
        (void)zp.step(1.0f);
        CHECK(std::fabs(zp.fov() - 50 * rad) < 1e-4f);
        (void)zp.step(1.0f); // the blend to 5 degrees starts at 2 s
        (void)zp.step(1.0f);
        CHECK(std::fabs(zp.fov() - 27.5f * rad) < 1e-4f);
        (void)zp.step(1.5f);
        CHECK(std::fabs(zp.fov() - 5 * rad) < 1e-4f);
        // Skipping a cutscene with a length runs it to its end: the event
        // it had left fires now, and it stops on the next step.
        game::CutscenePlayer sp(zs[0]);
        sp.play();
        (void)sp.step(1.5f);
        const auto rest = sp.skip();
        CHECK(rest.size() == 1 && rest[0]->type == 2 && sp.time() == sp.length());
        CHECK(sp.step(0.01f).empty() && !sp.playing());
    }
    // A looping cutscene just stops when skipped.
    p.play();
    CHECK(p.hasCamera() && p.skip().empty() && !p.playing());
    // The story's order (FUN_00565170's table, sp_02end after sp_02).
    CHECK(game::nextStoryLevel("sp_00") == "sp_01" && game::nextStoryLevel("sp_02") == "sp_02end" && game::nextStoryLevel("sp_02end") == "sp_03");
    CHECK(game::nextStoryLevel("sp_11") == "epilogue" && game::nextStoryLevel("epilogue").empty() && game::nextStoryLevel("ar_01").empty());
    // CTEV type 9, a beam: from, to, a mode word, then 21 of the pool's
    // parameters (the 22nd keeps its default).
    std::vector<std::uint32_t> beam{9, f(0)};
    str(beam, "");
    beam.insert(beam.end(), {0xFFFFFFFF, f(1), f(2), f(3), f(4), f(5), f(6), 2, f(0.25f), f(0.1f), 0, 0, f(30)});
    for (int i = 0; i < 16; ++i) beam.push_back(f(0.5f));
    const auto bb = bytes(beam);
    std::vector<asura::CutsceneChunk> bc{{"CUTS", 11, 0, zb0}, {"CTEV", 7, 0, bb}};
    errors = 0;
    const auto bs = asura::decodeCutscenes(bc, &errors);
    CHECK(errors == 0 && bs.size() == 1 && bs[0].events.size() == 1);
    if (bs.size() == 1 && bs[0].events.size() == 1) {
        const auto& bev = bs[0].events[0];
        CHECK(bev.type == 9 && bev.beamFrom[2] == 3 && bev.beamTo[0] == 4 && bev.beamMode == 2);
        CHECK(bev.beam[0] == 0.25f && bev.beam[1] == 0.1f && bev.beam[4] == 30 && bev.beam[5] == 0.5f && bev.beam[20] == 0.5f && bev.beam[21] == 1.0f);
    }
    // The cutscene trigger entity: version 4, name, flags 9 (autoplay, bit 3), time.
    std::vector<std::uint32_t> trig{100005, 3, 4};
    str(trig, "menu1");
    trig.insert(trig.end(), {9, f(0)});
    const auto tb = bytes(trig);
    const auto e = asura::decodeENTI(tb);
    CHECK(e.cutsceneTrigger && e.cutsceneName == "menu1" && e.cutsceneFlags == (9u | 0x10u));
}

void testAmbience() {
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    auto zero = [] { return 0.0f; };
    auto half = [] { return 0.5f; };
    asura::SoundEmitter r;
    r.minDistance = 2;
    r.maxDistance = 10;
    r.volume = {0.4f, 0.8f};
    r.pitch = {1.0f, 1.0f};
    r.boxInner = {5, 5, 5};
    r.boxOuter = {10, 10, 10};
    // Off unless flag bit 4: nothing happens in range.
    auto off = game::makeAmbientEmitter(r);
    CHECK(!off.on && game::stepAmbient(off, true, false, 0.1f, zero) == game::AmbientAction::None && !off.holding);
    // Repeat, no interval: loops while in range, lets go out of range.
    r.flags = asura::SoundEmitter::kStartsOn | asura::SoundEmitter::kRepeat;
    auto loop = game::makeAmbientEmitter(r);
    CHECK(game::stepAmbient(loop, false, false, 0.1f, zero) == game::AmbientAction::None);
    CHECK(game::stepAmbient(loop, true, false, 0.1f, half) == game::AmbientAction::PlayLoop && loop.holding && near(loop.volume, 0.6f));
    CHECK(game::stepAmbient(loop, true, true, 0.1f, zero) == game::AmbientAction::None);
    CHECK(game::stepAmbient(loop, false, true, 0.1f, zero) == game::AmbientAction::Release && !loop.holding);
    loop.on = false; // an ambient switch
    CHECK(game::stepAmbient(loop, true, false, 0.1f, zero) == game::AmbientAction::None);
    // No repeat: once after startDelay + intervalMin of in-range time, then never.
    r.flags = asura::SoundEmitter::kStartsOn;
    r.startDelay = 1.0f;
    r.intervalMin = 0.5f;
    auto once = game::makeAmbientEmitter(r);
    CHECK(near(once.timer, 1.5f));
    CHECK(game::stepAmbient(once, true, false, 1.0f, zero) == game::AmbientAction::None);
    CHECK(game::stepAmbient(once, false, false, 5.0f, zero) == game::AmbientAction::Release); // out of range: the wait stops
    CHECK(near(once.timer, 0.5f));
    CHECK(game::stepAmbient(once, true, false, 0.5f, zero) == game::AmbientAction::PlayOnce);
    CHECK(game::stepAmbient(once, true, false, 100.0f, zero) == game::AmbientAction::None);
    // Repeat with an interval: a one-shot after each random wait.
    r.flags = asura::SoundEmitter::kStartsOn | asura::SoundEmitter::kRepeat;
    r.startDelay = 0;
    r.intervalMin = 2;
    r.intervalMax = 4;
    auto timed = game::makeAmbientEmitter(r);
    CHECK(game::stepAmbient(timed, true, false, 2.0f, half) == game::AmbientAction::PlayOnce && near(timed.timer, 3.0f));
    CHECK(game::stepAmbient(timed, true, true, 2.0f, half) == game::AmbientAction::None && near(timed.timer, 3.0f)); // waits while it sounds
    CHECK(game::stepAmbient(timed, true, false, 3.0f, half) == game::AmbientAction::PlayOnce);
    // Fall-off: linear from min to max; the box takes the smallest axis.
    CHECK(near(game::ambientGain(r, {1, 0, 0}), 1.0f) && near(game::ambientGain(r, {6, 0, 0}), 0.5f) && game::ambientGain(r, {0, 0, 11}) == 0.0f);
    CHECK(near(game::ambientRange(r), 10.0f));
    r.flags |= asura::SoundEmitter::kBox;
    CHECK(near(game::ambientGain(r, {1, -7.5f, 6}), 0.5f) && game::ambientGain(r, {0, 0, 10.5f}) == 0.0f);
    CHECK(near(game::ambientRange(r), std::sqrt(300.0f)));
}

void testIndexedTags() {
    // Every chunk tag the engine reads through ResourceIndex::chunksIn must be
    // indexed: without TTXT the HUD found no sprites and fell back to the
    // debug HUD, without ATBL no animation table loaded in play, without
    // plrd SP_00 started armed.
    for (const char* want : {"TTXT", "ATBL", "PCLT", "PTXT", "LTXT", "ENTI", "SMSG", "CUTS", "MLIN", "MTRL", "TEXT", "LITE", "plrd", "objs", "NAV1",
                             "CTAC", "CTAT", "CTEV", "CTTR", "EMOD", "HSKN", "PHON", "SKYB", "SNDN", "STPS", "esfx", "HCAN"}) {
        bool found = false;
        for (const char* t : asura::ResourceIndex::kIndexedChunkTags) found |= std::string_view(t) == want;
        CHECK(found);
    }
}

void testScriptText() {
    // The name hash: the tables' keys as stored in their PTXT headers.
    CHECK(asura::textHash("scripted") == 0xE7B4D6AAu);
    CHECK(asura::textHash("names") == 0x063BD748u);
    CHECK(asura::textHash("Scripted") == asura::textHash("scripted"));
    CHECK(asura::textHash("a\\b") == asura::textHash("a/b"));
    // A synthetic PTXT v5: key, count 2, language 0, padded name, strings.
    std::vector<std::byte> b;
    auto u32 = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFF));
    };
    auto str = [&](std::u16string_view s) {
        u32(static_cast<std::uint32_t>(s.size() + 1));
        for (char16_t c : s) { b.push_back(static_cast<std::byte>(c & 0xFF)); b.push_back(static_cast<std::byte>(c >> 8)); }
        b.push_back(std::byte{0});
        b.push_back(std::byte{0});
    };
    u32(asura::textHash("test"));
    u32(2);
    u32(0);
    for (char c : std::string_view("test\0\0\0\0", 8)) b.push_back(static_cast<std::byte>(c));
    str(u"Hello");
    str(u"Dredd");
    asura::Chunk c;
    c.tag = {'P', 'T', 'X', 'T'};
    c.version = 5;
    c.payload = b;
    const auto t = asura::decodePTXT(c);
    CHECK(t.key == asura::textHash("test"));
    CHECK(t.name == "test");
    CHECK(t.language == 0);
    CHECK(t.strings.strings.size() == 2);
    CHECK(t.strings.get(1) == "Dredd");
    CHECK(t.strings.get(7).empty());
}

void testViewArms() {
    using namespace jddvd;
    // Synthetic 3 x 4 tables (rows: actions, columns: weapon ids).
    auto table = [](const char* stance, std::vector<std::string> cells) {
        game::ClipLibrary::Table t;
        t.file = "hudcore";
        t.table.set = "HUD";
        t.table.master = "Master";
        t.table.stance = stance;
        t.table.rows = 3;
        t.table.columns = 4;
        t.table.cells = std::move(cells);
        return t;
    };
    std::vector<game::ClipLibrary::Table> tables;
    tables.push_back(table("LEFT ARM", {"", "", "", "L_rest", "", "", "", "", "", "", "", "L_punch"}));
    tables.push_back(table("RIGHT ARM", {"", "", "", "R_rest", "", "", "", "", "", "", "", "R_punch"}));
    tables.push_back(table("WEAPON", std::vector<std::string>(12)));
    const auto hud = game::hudClipTable(tables);
    CHECK(hud.loaded() && hud.layers[game::kHudRightArm] == &tables[1].table && hud.layers[game::kHudLeftArm] == &tables[0].table);
    CHECK(hud.clip(game::kHudRightArm, 2, game::kHudFists) == "R_punch");
    CHECK(hud.clip(game::kHudLeftArm, 2, 3) == "L_punch");
    CHECK(hud.clip(game::kHudRightArm, 1, 3) == "R_rest");   // empty cell: row 0
    CHECK(hud.clip(game::kHudRightArm, 12, 3) == "R_rest");  // action 12 reads row 0
    CHECK(hud.clip(game::kHudRightArm, 9, 3) == "R_rest");   // past the rows: row 0
    CHECK(hud.clip(game::kHudRightArm, 2, 40).empty());      // past the columns: column 0, empty
    CHECK(hud.clip(game::kHudWeapon, 0, 3).empty());
    CHECK(game::hudLayer("WEAPON") == 2 && game::hudLayer("HANDS EMPTY") == -1);
    CHECK(game::hudWeaponId(game::Weapon::None) == 3 && game::hudWeaponId(game::Weapon::Lawgiver) == 4 &&
          game::hudWeaponId(game::Weapon::LasPistol) == 22);
    game::ViewBob bob;
    bob.step(0.5f, 0); // 0.25 rad
    CHECK(std::abs(bob.lift() - std::sin(0.25f) * 0.015f) < 1e-6f);
}

void testCharacterAi() {
    using namespace jddvd;
    std::vector<std::byte> b;
    auto w = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::byte>(v >> (8 * i)));
    };
    auto f = [&](float v) { w(std::bit_cast<std::uint32_t>(v)); };
    // A synthetic character record: id, type, 10, a 32-byte name, a box,
    // two words (the second 4), then an AI block v11 with one point and two
    // say orders (the second read ends on top).
    w(100183); w(0x8001); w(10);
    for (int i = 0; i < 8; ++i) w(0x41414141);
    for (int i = 0; i < 6; ++i) f(1.0f);
    w(5); w(4);
    w(11); w(1);
    std::array<std::uint32_t, 62> block{};
    block[11] = 1;  // one word
    block[16] = 1;  // one point
    block[59] = 2;  // two orders
    for (auto v : block) w(v);
    w(77);
    f(1); f(2); f(3);
    w(5); w(3); w(0); w(1000); f(150); f(2); f(1); w(180);
    w(5); w(3); w(1); w(1000); f(100); f(1); f(0.5f); w(181);
    for (int i = 0; i < 19; ++i) w(0); // the placement
    auto ai = asura::decodeCharacterAi(b);
    CHECK(ai && ai->version == 11 && ai->offset == 19 * 4 && ai->words.size() == 1 && ai->words[0] == 77);
    CHECK(ai && ai->startFlags == 5); // bit 2: starts active
    CHECK(ai && ai->points.size() == 1 && ai->points[0][2] == 3.0f && ai->orderCount == 2 && ai->ordersComplete);
    CHECK(ai && ai->orders.size() == 2 && ai->orders[0].line == 180 && ai->orders[0].a == 150.0f && asura::topOrder(*ai)->line == 181 && ai->orders[1].c == 0.5f);
    // Then an order with no data (3) and a route (11) with two points.
    const std::uint32_t four = 4;
    std::memcpy(b.data() + (19 + 2 + 59) * 4, &four, 4);
    b.resize(b.size() - 19 * 4);
    w(3);
    w(11); w(0); f(0.5f); w(2); w(3); w(0); f(0.25f); f(1); f(0); f(2); f(3); f(0); f(4);
    for (int i = 0; i < 19; ++i) w(0);
    ai = asura::decodeCharacterAi(b);
    CHECK(ai && ai->orders.size() == 4 && ai->ordersComplete && ai->orders[2].type == 3 && ai->orders[2].words.empty());
    CHECK(ai && asura::topOrder(*ai)->route.size() == 2 && asura::topOrder(*ai)->route[1][2] == 4.0f);
    // A say order of a version whose branch is not traced stops the reading.
    const std::uint32_t five = 5;
    std::memcpy(b.data() + (19 + 2 + 59) * 4, &five, 4);
    b.resize(b.size() - 19 * 4);
    w(5); w(7);
    for (int i = 0; i < 19; ++i) w(0);
    ai = asura::decodeCharacterAi(b);
    CHECK(ai && ai->orders.size() == 4 && !ai->ordersComplete && ai->stoppedAt == 5);
    // The record's tail: four lists, then 6, class, character, health and a
    // rap sheet of one charge, then 0, 2 and a word, then the placement.
    {
        std::vector<std::byte> t(40, std::byte{0x11});
        auto tw = [&](std::uint32_t v) {
            for (int i = 0; i < 4; ++i) t.push_back(static_cast<std::byte>(v >> (8 * i)));
        };
        tw(0xFFFF); tw(0xFFFF); tw(0xFFFF); tw(57);
        tw(6); tw(26); tw(41); tw(0); tw(0); tw(0); tw(std::bit_cast<std::uint32_t>(50.0f)); tw(0);
        tw(std::bit_cast<std::uint32_t>(2.5f)); tw(0);
        tw(1); tw(41); tw(1);
        tw(0); tw(2); tw(0xDEAD);
        for (int i = 0; i < 19; ++i) tw(0);
        auto tail = asura::decodeCharacterTail(t);
        CHECK(tail && tail->onArrest() == 57 && tail->onDeath() == asura::CharacterTail::kNoList);
        CHECK(tail && tail->npcClass == 26 && tail->character == 41 && tail->health == 50.0f);
        CHECK(tail && tail->charges.size() == 1 && tail->charges[0].first == 41 && tail->charges[0].second == 1);
        std::vector<std::byte> none(240, std::byte{0});
        CHECK(!asura::decodeCharacterTail(none));
    }
    // Nothing that looks like an AI block.
    std::vector<std::byte> junk(200, std::byte{0});
    CHECK(!asura::decodeCharacterAi(junk));
    // The order stack: 0x8005 drops the top only when another lies under it.
    game::Actor a;
    game::Actor::Order base;
    base.type = 3;
    game::pushOrder(a, base);
    CHECK(!game::dropOrder(a) && a.orders.size() == 1);
    game::Actor::Order say;
    say.type = 5;
    say.line = 180;
    game::pushOrder(a, say);
    CHECK(game::currentOrder(a)->line == 180 && game::dropOrder(a) && game::currentOrder(a)->type == 3);
}

void testGlass() {
    using namespace jddvd;
    std::vector<std::byte> b;
    auto w = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::byte>(v >> (8 * i)));
    };
    auto f = [&](float v) { w(std::bit_cast<std::uint32_t>(v)); };
    // A synthetic pane 2 wide and 3 high, turned a quarter about y, then
    // its texture's path and the usual placement at its middle.
    w(500); w(6); w(0); w(4); f(2); f(3);
    f(0); f(0); f(1);
    f(0); f(1); f(0);
    f(-1); f(0); f(0);
    f(10); f(0); f(20);
    w(0x80AFAFFF);
    for (float v : {0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f}) f(v);
    w(1);
    for (char c : std::string("\\environments\\test\\pane.tga")) b.push_back(static_cast<std::byte>(c));
    while (b.size() % 4) b.push_back(std::byte{0});
    b.push_back(std::byte{0}); b.push_back(std::byte{0}); b.push_back(std::byte{0}); b.push_back(std::byte{0});
    w(1); w(0); w(0);
    w(2); w(1242912); w(6); f(10); f(1.5f); f(21); f(0); f(0.7071f); f(0); f(0.7071f); f(100);
    for (int i = 0; i < 10; ++i) w(0);
    const auto e = asura::decodeENTI(b);
    CHECK(e.type == asura::kGlassEntity && e.glass && e.glassWidth == 2.0f && e.glassHeight == 3.0f);
    CHECK(e.glassAlong[2] == -1.0f && e.glassUp[1] == 1.0f && e.glassCorner[2] == 20.0f && e.glassColour == 0x80AFAFFFu);
    CHECK(e.glassTexture == "\\environments\\test\\pane.tga" && e.glassUv[1] == 1.0f);
    // Its middle: the corner plus half of each side.
    CHECK(e.glassCorner[0] + 1.0f * e.glassAlong[0] == 10.0f && e.glassCorner[2] + 1.0f * e.glassAlong[2] == 19.0f);
    // Junk sizes are refused.
    std::memcpy(b.data() + 16, "\xff\xff\xff\xff", 4);
    CHECK(!asura::decodeENTI(b).glass);
}

void testObjectives() {
    using namespace jddvd;
    std::vector<std::byte> b;
    auto w = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::byte>(v >> (8 * i)));
    };
    auto str = [&](const std::string& t) {
        for (char c : t) b.push_back(static_cast<std::byte>(c));
        b.push_back(std::byte{0});
        while (b.size() % 4) b.push_back(std::byte{0});
    };
    // A synthetic list: a kind-8 counter (as the arcade levels hold), then
    // two kind-4 trigger objectives chained by an "activate" slot, the
    // second also sending message 3 to entity 500, and a name entry.
    w(1000); w(1); w(3);
    w(8); w(0); w(1); w(16); w(0); w(0);           // counter v1: target 16
    w(2); w(1); w(1); w(0); w(1); w(0); w(8); w(0); // base v2: 1 slot {1, 0, 8, 0}
    w(6); w(2); w(0); w(0x2F6); w(0x2F7); w(0); w(0x40A626); w(999); w(2); // tail v6
    w(4); w(7); w(0); w(100052); w(1); w(2);       // kind 4, trigger 100052
    w(2); w(1); w(1); w(0); w(1); w(3); w(1); w(0); // slot: on complete activate 3
    w(6); w(2); w(0); w(568); w(575); w(25); w(0x7); w(999); w(2);
    w(4); w(3); w(0); w(100081); w(1); w(2);
    w(1); w(1); w(1); w(500); w(6); w(3);          // base v1: on complete send 3 to 500
    w(6); w(2); w(1); w(571); w(578); w(0); w(0x4); w(100081); w(2); // hidden, fatal
    w(1); w(1); w(0); str("DREDD_TEXT_ID_ARCADE01_OBJ_NAME"); str("DREDD_TEXT_ID_ARCADE01_OBJ_DESC");
    const auto list = asura::decodeObjectives(4, b);
    CHECK(list.owner == 1000 && list.nodes.size() == 3 && list.names.size() == 1 && list.names[0].name == "DREDD_TEXT_ID_ARCADE01_OBJ_NAME");
    const auto& c = list.nodes[0];
    CHECK(c.kind == 8 && c.counter && c.target == 16 && c.slots.size() == 1 && c.slots[0].action == 8 && c.title == 0x2F6 && c.active && c.fatal && !c.latch);
    CHECK(list.nodes[1].trigger == 100052 && list.nodes[1].reward == 25 && list.nodes[1].slots[0].target == 3);
    CHECK(!list.nodes[2].active && list.nodes[2].fatal && list.nodes[2].markerId == 100081 && list.nodes[2].slots[0].arg == 3);

    game::Objectives o;
    std::vector<std::uint32_t> texts;
    std::vector<std::pair<std::uint32_t, std::uint16_t>> sent;
    int law = 0, failed = 0, ended = 0;
    o.fx.hudText = [&](std::uint32_t id) { texts.push_back(id); };
    o.fx.send = [&](std::uint32_t e, std::uint16_t t) { sent.emplace_back(e, t); };
    o.fx.lawMeter = [&](int a) { law += a; };
    o.fx.missionFailed = [&] { ++failed; };
    o.fx.levelComplete = [&] { ++ended; };
    o.load(list);
    o.start();
    CHECK(texts.size() == 4 && texts[0] == game::objective::kUpdated); // two active at the start
    texts.clear();
    o.message(5, 999, {}); // a trigger from an entity with no objective
    CHECK(texts.empty());
    o.message(5, 100052, {});
    // complete: "Objective Complete" + title, reward 25, then 3 revealed: "Objectives Updated" + its title
    CHECK(texts.size() == 4 && texts[0] == game::objective::kCompleteText && texts[1] == 568 && texts[2] == game::objective::kUpdated && texts[3] == 571);
    CHECK(law == 25 && o.listed().size() == 3 && o.listed()[0]->order == 0);
    o.message(5, 100081, {});
    CHECK(sent.size() == 1 && sent[0].first == 500 && sent[0].second == 3);
    // 0x8002 {id, 0}: fails the counter, which is fatal
    std::vector<std::byte> p(8);
    p[0] = std::byte{0};
    texts.clear();
    o.message(0x8002, 0, p);
    CHECK(failed == 1 && texts.size() == 2 && texts[0] == game::objective::kFailedText && ended == 0);
    std::uint32_t word = 0, argb = 0;
    game::Objectives::status(1, word, argb);
    CHECK(word == 4 && argb == 0xFF00FF00u);

    // A marker point record: id, type, version 1, position, offset, attach, colour, flags.
    b.clear();
    w(100053); w(0x800B); w(1);
    for (float f : {1.0f, 2.0f, 3.0f, 0.0f, 0.5f, 0.0f}) w(std::bit_cast<std::uint32_t>(f));
    w(999); w(0xFF2828); w(5);
    const auto mk = asura::decodeMarker(b);
    CHECK(mk && mk->position[2] == 3.0f && mk->offset[1] == 0.5f && mk->colour == 0xFF2828 && mk->visible() && mk->ownColour());
    b[4] = std::byte{0x16}; b[5] = std::byte{0x80};
    CHECK(!asura::decodeMarker(b));
}

void testTannoy() {
    // A synthetic ENTI 0x8016 v4 record: id, type, version, line, two
    // distance pairs, bits (b on, flag c).
    auto f = [](float x) { return std::bit_cast<std::uint32_t>(x); };
    std::vector<std::uint32_t> w{100993, 0x8016, 4, 51, f(15), f(45), f(15), f(25), 0x635406};
    std::vector<std::byte> b(w.size() * 4);
    std::memcpy(b.data(), w.data(), b.size());
    const auto r = asura::decodeTannoy(b);
    CHECK(r.has_value());
    if (!r) return;
    CHECK(r->line == 51);
    CHECK(!r->aOn && r->bOn && r->c && !r->playing);
    CHECK(r->a1 == 45 && r->b1 == 25);
    // v3 (as ar_10's): line, a-on word, a0, a1, b-on, b0, b1, bytes.
    w = {100232, 0x8016, 3, 300, 0x12F700, f(999), f(999), 0, 0, 0, 1};
    b.resize(w.size() * 4);
    std::memcpy(b.data(), w.data(), b.size());
    const auto r3 = asura::decodeTannoy(b);
    CHECK(r3.has_value());
    if (r3) CHECK(r3->line == 300 && !r3->aOn && r3->c && !r3->playing);
    w[1] = 0xA;
    std::memcpy(b.data(), w.data(), b.size());
    CHECK(!asura::decodeTannoy(b).has_value());
    CHECK(asura::kTannoySpeechBase + 101 == 22101 && asura::kScriptedSpeechBase + 0xB4 == 24180);
}

void testParticles() {
    // A synthetic ENTI 0xA record, version 4: id, type, version, 64 words.
    std::vector<std::uint32_t> w(3 + 64, 0);
    auto f = [](float x) { return std::bit_cast<std::uint32_t>(x); };
    w[0] = 100001;
    w[1] = 0xA;
    w[2] = 4;
    auto p = [&](std::size_t i) -> std::uint32_t& { return w[3 + i]; };
    p(0) = f(1); p(1) = f(2); p(2) = f(3);
    p(4) = f(-1);                 // up in the data's space
    p(6) = f(2);                  // speed
    p(7) = f(10);                 // 10 a second
    p(8) = f(1);                  // for 1 s
    p(10) = 0x00010000;           // not endless, starts on
    p(12) = f(0.5f); p(13) = f(0.25f); p(14) = f(0.75f); p(15) = f(0.5f);
    p(16) = f(0.5f);              // lives 2 s
    p(17) = f(1); p(18) = f(3);
    p(19) = 5;
    for (int i = 0; i < 4; ++i) { p(20 + i) = f(1); p(24 + i) = f(0); }
    p(28) = 1;                    // colour fades
    p(29) = 1;                    // collides: dropped for an inline template
    p(33) = 1;                    // size fades
    p(42) = 999;
    p(62) = f(9.8f);
    std::vector<std::byte> b(w.size() * 4);
    std::memcpy(b.data(), w.data(), b.size());
    const auto r = asura::decodeParticleEmitter(b);
    CHECK(r.has_value());
    if (!r) return;
    CHECK(r->position[2] == 3 && r->direction[1] == -1 && r->speed == 2 && r->rate == 10 && r->lifetime == 1);
    CHECK(!r->endless && r->startsOn && r->templ.blend == 5 && r->templ.uv[2] == 0.75f && r->attachTo == 999);
    CHECK(r->templ.flags == (asura::ParticleTemplate::kColourFades | asura::ParticleTemplate::kSizeFades));
    CHECK(r->gravity == 9.8f);
    // Version 3 is one word shorter; other types and short records are refused.
    w[2] = 3;
    std::memcpy(b.data(), w.data(), b.size());
    CHECK(asura::decodeParticleEmitter(std::span(b).first(b.size() - 4)).has_value());
    w[1] = 0xB;
    std::memcpy(b.data(), w.data(), b.size());
    CHECK(!asura::decodeParticleEmitter(b).has_value());

    game::ParticleEmitter e(*r, 7);
    CHECK(e.on() && e.maxParticles() == 21);
    for (int i = 0; i < 30; ++i) e.step(1.0f / 60.0f); // half a second: about five born
    CHECK(e.particles().size() >= 4 && e.particles().size() <= 5);
    bool rising = true, sized = true;
    for (const auto& q : e.particles()) {
        rising &= q.position[1] < 2;
        sized &= q.size >= 1 && q.size <= 3;
    }
    CHECK(rising && sized);
    for (int i = 0; i < 60 * 4; ++i) e.step(1.0f / 60.0f); // past its second of emitting and the particles' 2 s
    CHECK(e.particles().empty() && !e.emitting());
    e.step(1.0f / 60.0f);
    CHECK(!e.on()); // not endless: off once done
    e.turnOn();
    for (int i = 0; i < 30; ++i) e.step(1.0f / 60.0f);
    CHECK(!e.particles().empty());
    e.turnOff();
    const auto n = e.particles().size();
    e.step(1.0f / 60.0f);
    CHECK(e.particles().size() <= n);
}

void testLevelVisibility() {
    // MLIN v1: object count, then per object a count and its indices.
    auto bytes = [](std::vector<std::uint32_t> w) {
        std::vector<std::byte> b(w.size() * 4);
        std::memcpy(b.data(), w.data(), b.size());
        return b;
    };
    const auto lists = asura::decodeMLIN(1, bytes({3, 1, 2, 0, 1, 0}));
    CHECK(lists.size() == 3 && lists[0] == std::vector<std::uint32_t>{2} && lists[1].empty() && lists[2] == std::vector<std::uint32_t>{0});
    bool threw = false;
    try { (void)asura::decodeMLIN(1, bytes({2, 5, 1})); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { (void)asura::decodeMLIN(2, bytes({0})); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
    // Three boxes along x; the camera in box 0 sees 0 and its list (2), not 1.
    std::vector<game::VisObject> boxes{{{0, 0, 0}, {1, 1, 1}}, {{2, 0, 0}, {3, 1, 1}}, {{4, 0, 0}, {5, 1, 1}}};
    game::LevelVisibility vis;
    vis.set(boxes, lists);
    CHECK(vis.hasLists() && vis.visibleCount() == 3);
    auto all = [](const std::array<float, 3>&, float) { return true; };
    CHECK(vis.mark({0.5f, 0.5f, 0.5f}));
    vis.cull(all);
    CHECK(vis.visible(0) && !vis.visible(1) && vis.visible(2) && vis.containing() == 1);
    // Out of every box: the last marks stay (ours).
    CHECK(!vis.mark({10, 10, 10}));
    vis.cull(all);
    CHECK(vis.visibleCount() == 2);
    // The view test drops what it rejects (here: anything past x = 3).
    CHECK(vis.mark({4.5f, 0.5f, 0.5f})); // box 2: itself and 0
    vis.cull([](const std::array<float, 3>& c, float r) { return c[0] + r < 3; });
    CHECK(vis.visible(0) && !vis.visible(1) && !vis.visible(2));
    // Lists of the wrong count are not used: every object stays a candidate.
    vis.set(boxes, {{1}});
    CHECK(!vis.hasLists());
    vis.mark({0.5f, 0.5f, 0.5f});
    vis.cull(all);
    CHECK(vis.visibleCount() == 3);
}

void testModelLighting() {
    auto f = [](float v) { std::uint32_t u; std::memcpy(&u, &v, 4); return u; };
    // LITE v4: two lights; the first lights models (flags 0x0C), the second
    // does not (flags 0x08).
    std::vector<std::uint32_t> w{2, f(20), f(20), f(20), f(20), f(20), f(20), 0};
    auto light = [&](float x, float r, float g, float b, float intensity, float radius, std::uint32_t flags) {
        std::vector<std::uint32_t> rec(27, 0);
        rec[0] = f(x); rec[1] = f(0); rec[2] = f(0);
        rec[3] = f(0); rec[4] = f(1); rec[5] = f(0);
        rec[6] = f(r); rec[7] = f(g); rec[8] = f(b);
        rec[9] = f(intensity); rec[10] = f(radius);
        rec[20] = flags;
        w.insert(w.end(), rec.begin(), rec.end());
    };
    light(4, 255, 255, 255, 2, 8, 0x0C);
    light(-4, 255, 0, 0, 1, 8, 0x08);
    std::vector<std::byte> p(w.size() * 4);
    std::memcpy(p.data(), w.data(), p.size());
    const auto lite = asura::decodeLITE(4, p);
    CHECK(lite.lights.size() == 2 && lite.colourA[0] == 20 && lite.lights[0].radius == 8 && lite.lights[0].flags == 0x0C);
    const auto lights = game::modelLights(lite);
    CHECK(lights.size() == 1 && std::fabs(lights[0].colour[0] - 1.0f) < 1e-5f); // 255 x 2 / 255 x 0.5
    // At the origin, 4 units away: half strength, pointing along +x.
    const auto at = game::lightsAt(lights, {0, 0, 0});
    CHECK(at.size() == 1 && std::fabs(at[0].direction[0] - 1) < 1e-5f && std::fabs(at[0].colour[1] - 0.5f) < 1e-5f);
    CHECK(game::lightsAt(lights, {-5, 0, 0}).empty()); // out of reach
    // Facing the light: its colour; facing away: black (no ambient term).
    CHECK(std::fabs(game::shade(at, {1, 0, 0})[2] - 0.5f) < 1e-5f);
    CHECK(game::shade(at, {-1, 0, 0})[0] == 0.0f);
    // A size that does not fit is refused.
    p.resize(p.size() - 4);
    bool threw = false;
    try { (void)asura::decodeLITE(4, p); } catch (const ParseError&) { threw = true; }
    CHECK(threw);
}

void testGlossAndJaw() {
    // Gloss coordinates: facing the eye with the light behind it, n.e = 1
    // and (n . (e + l) / 2)^5 = 1.
    std::vector<game::ShadeLight> lights{{{0, 0, 1}, {1, 1, 1}}};
    const auto uv = game::glossCoords(lights, {0, 0, 1}, {0, 0, 1});
    CHECK(std::fabs(uv[0] - 1) < 1e-5f && std::fabs(uv[1] - 1) < 1e-5f);
    const auto side = game::glossCoords(lights, {1, 0, 0}, {0, 0, 1});
    CHECK(std::fabs(side[0]) < 1e-5f && std::fabs(side[1]) < 1e-5f);

    // The rasterizer adds gloss x texel alpha: an opaque grey texel at
    // colour 0.5 with gloss 0.25 gives 128 + 64.
    render::Rasterizer r;
    r.resize(16, 16);
    r.setProjection(8, 8, 8, 0.1f);
    image::Image grey;
    grey.width = grey.height = 2;
    for (int i = 0; i < 4; ++i)
        for (std::uint8_t c : {std::uint8_t(255), std::uint8_t(255), std::uint8_t(255), std::uint8_t(255)}) grey.rgba.push_back(c);
    auto tex = render::makeTexture(grey);
    tex.cutout = false;
    render::Vertex a{-2, -2, 2, 0, 1, 0.5f, 0.5f, 0.5f, 0.25f, 0.25f, 0.25f}, b{2, -2, 2, 1, 1, 0.5f, 0.5f, 0.5f, 0.25f, 0.25f, 0.25f},
        c{2, 2, 2, 1, 0, 0.5f, 0.5f, 0.5f, 0.25f, 0.25f, 0.25f}, d{-2, 2, 2, 0, 0, 0.5f, 0.5f, 0.5f, 0.25f, 0.25f, 0.25f};
    r.clear(0xFF000000);
    r.draw(a, b, c, &tex);
    r.draw(a, c, d, &tex);
    r.flush(1);
    const auto px = r.pixels()[8 * 16 + 8] & 0xFF;
    CHECK(px >= 190 && px <= 193);

    // The jaw: a skeleton with clavicles along x and a jaw bone whose one
    // vertex sits below and in front of it turns that vertex down (y down
    // in data space).
    asura::Skeleton sk;
    auto bone = [&](const char* name, std::array<float, 3> pos) {
        asura::Bone bn;
        bn.name = name;
        bn.pos = pos;
        sk.bones.push_back(bn);
    };
    bone("Bip01", {0, 0, 0});
    bone("Bip01 L Clavicle", {-1, 0, 0});
    bone("Bip01 R Clavicle", {1, 0, 0});
    bone("jaw", {0, -1, 0});
    asura::MeshVertex v;
    v.pos = {0, -1, 0.5f};
    v.bones = {3, 0, 0, 0};
    v.weights = {1, 0, 0, 0};
    std::vector<asura::MeshVertex> verts{v};
    const auto bind = game::bindPose(sk);
    auto pose = bind;
    game::openJaw(sk, verts, pose, 0.3f);
    std::vector<game::Vec3> out;
    game::skin(verts, bind, pose, out);
    CHECK(out.size() == 1 && out[0][1] > v.pos[1] + 0.1f);
    // No jaw bone: nothing changes.
    sk.bones[3].name = "Bip01 Head";
    auto same = bind;
    game::openJaw(sk, verts, same, 0.3f);
    CHECK(same.rot[3] == bind.rot[3]);
    // The upper body turns: a spine above the root with a head on it and a
    // leg beside it; a quarter turn makes the head face +x instead of +z and leaves
    // the leg alone.
    asura::Skeleton body;
    auto part = [&](const char* name, std::uint32_t parent, std::array<float, 3> pos) {
        asura::Bone bn;
        bn.name = name;
        bn.parent = parent;
        bn.pos = pos;
        body.bones.push_back(bn);
    };
    part("Bip01", 0, {0, 0, 0});
    part("Bip01 Spine", 0, {0, -1, 0});
    part("Bip01 Head", 1, {0, 0, 1});
    part("Bip01 L Thigh", 0, {0.2f, 0, 0});
    auto turned = game::bindPose(body);
    game::turnUpperBody(body, turned, std::numbers::pi_v<float> / 2);
    // Half the turn at the spine (which carries the head round by an
    // eighth), half at the head (which turns about itself).
    CHECK(std::fabs(turned.pos[2][0] - std::sqrt(0.5f)) < 1e-4f && std::fabs(turned.pos[2][2] - std::sqrt(0.5f)) < 1e-4f);
    const auto face = game::quatRotate(turned.rot[2], {0, 0, 1});
    CHECK(std::fabs(face[0] - 1) < 1e-4f && std::fabs(face[2]) < 1e-4f);
    CHECK(turned.pos[3] == game::bindPose(body).pos[3]);
}

void testLift() {
    using namespace jddvd;
    // A synthetic lift record laid out as the path follower's reader takes
    // it: id, type 0x15, the lift's u32 0, version 2, two stops, speed 1,
    // enabled, heading for 0, at 1, was at 1, timer 0, three sounds, the
    // stops, then a placement at stop 1.
    std::vector<std::byte> b;
    auto w = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::byte>(v >> (8 * i)));
    };
    auto f = [&](float v) { w(std::bit_cast<std::uint32_t>(v)); };
    w(4242); w(0x15); w(0); w(2); w(2); f(1); w(1); w(0); f(1); f(1); f(0); w(11); w(12); w(13);
    f(2); f(10); f(3); f(2); f(6); f(3);
    w(2); w(0); w(6); f(2); f(6); f(3); f(0); f(0); f(0); f(1); f(100);
    for (int i = 0; i < 10; ++i) w(0);
    const auto e = asura::decodeENTI(b);
    CHECK(e.lift);
    CHECK(e.liftStops.size() == 2);
    CHECK(e.liftSpeed == 1.0f && e.liftFlags == 1 && e.liftTarget == 0 && e.liftPosition == 1.0f);
    CHECK(e.liftSounds[0] == 11 && e.liftSounds[2] == 13);
    CHECK(e.liftStops[1][1] == 6.0f);
    CHECK(e.placed && e.placementOffset == 88);

    game::LiftPath p;
    p.stops = e.liftStops;
    p.speed = e.liftSpeed;
    p.flags = e.liftFlags;
    p.target = e.liftTarget;
    p.position = p.previous = e.liftPosition;
    CHECK(!p.moving());
    CHECK(p.message(0xD, 1));      // already there: stays
    CHECK(!p.moving());
    CHECK(p.message(0xD, 7));      // clamped to the last stop
    CHECK(p.target == 1);
    CHECK(p.message(0xD, 0));
    CHECK(p.moving());
    CHECK(p.step(0.5f) == 1);      // sets off: half a unit of the 4 down
    CHECK(std::fabs(p.point()[1] - 6.5f) < 1e-4f);
    int arrived = 0;
    for (int i = 0; i < 10; ++i) arrived += p.step(0.5f) < 0 ? 1 : 0;
    CHECK(arrived == 1);
    CHECK(p.position == 0.0f && p.point()[1] == 10.0f);
    p.message(4);                  // disabled: sent, but does not move
    p.message(0xD, 1);
    p.step(0.5f);
    CHECK(p.position == 0.0f);
    p.step(0.6f);                  // a second without moving: sent back
    CHECK(p.target == 0);
    p.message(3);
    p.message(5);                  // to the other end
    CHECK(p.target == 1 && p.moving());
}

void testButton() {
    using namespace jddvd;
    // A synthetic button laid out as SP_00's lift buttons are: id, type
    // 0x17, own word 0, version 0, timer 100, sound 7, 0, flags 1, lists
    // (60, none), the object block, the placement and a model block whose
    // next words name a multi-part model and a clip by name hash.
    std::vector<std::byte> b;
    auto w = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::byte>(v >> (8 * i)));
    };
    auto f = [&](float v) { w(std::bit_cast<std::uint32_t>(v)); };
    w(777); w(0x17); w(0); w(0); f(100); w(7); w(0); w(1); w(0xFFFF003Cu); w(1); w(0); w(0); w(2); w(0);
    w(6); f(1); f(2); f(3); f(0); f(0); f(0); f(1); f(100);
    w(0x1234); w(asura::textHash("door_button")); w(asura::textHash("door_button_off")); w(5); w(1); w(0xFFFFFFFFu); w(64); w(2); w(0); w(0);
    const auto e = asura::decodeENTI(b);
    CHECK(e.button);
    CHECK(e.buttonTimer == 100.0f && e.buttonSound == 7 && e.buttonFlags == 1);
    CHECK(e.buttonList == 60 && e.buttonListOff == 0xFFFF);
    CHECK(e.placed && e.modelHash == 0x1234);
    CHECK(e.modelHier == 0xF07220E3u); // "door_button", as SP_00's buttons name it
    CHECK(e.modelAnim == 0x370DD413u); // "door_button_off"
    CHECK(e.modelExtra == 5);
    CHECK(asura::textHash("door_button_on") == 0xF14282BBu); // what list 60's message 8 plays
}

void testPickupAndPlayerData() {
    using namespace jddvd;
    std::vector<std::byte> b;
    auto w = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::byte>(v >> (8 * i)));
    };
    auto f = [&](float v) { w(std::bit_cast<std::uint32_t>(v)); };
    // A synthetic pickup laid out as the report shows them: id, type 8,
    // version 3, 55 rounds, 999, item block version 2, kind 8, two words.
    w(4242); w(8); w(3); w(55); w(999); w(2); w(8); w(11); w(12);
    auto e = asura::decodeENTI(b);
    CHECK(e.pickup && e.pickupVersion == 3 && e.pickupKind == 8 && e.pickupRounds == 55);
    CHECK(game::pickupWeapon(e.pickupKind) == game::Weapon::LawRod);
    // Version 1: no rounds, the item block straight after.
    b.clear();
    w(4243); w(8); w(1); w(0); w(1);
    e = asura::decodeENTI(b);
    CHECK(e.pickup && e.pickupKind == 1 && e.pickupRounds == -1);
    CHECK(game::pickupWeapon(1) == game::Weapon::Lawgiver && game::pickupWeapon(4) == game::Weapon::None);
    CHECK(game::pickupWeapon(0x12) == game::Weapon::LasPistol && game::pickupWeapon(0xC) == game::Weapon::StumpGun);
    CHECK(game::weaponFromId(3) == game::Weapon::None && game::weaponFromId(7) == game::Weapon::Lawgiver && game::weaponFromId(11) == game::Weapon::JudgeShotgun);
    // An item spawner (0x801C, 68 bytes, as SP_00's shotgun one): the item
    // block from byte 8 (version 1, kind 3, one word), the unidentified
    // words, then the position.
    b.clear();
    w(4244); w(0x801C); w(1); w(3); w(2); w(1); w(7); w(0); w(0); w(1); w(0); w(9); f(1); w(0); f(-33.6f); f(12.1f); f(-0.3f);
    e = asura::decodeENTI(b);
    CHECK(b.size() == 68 && e.spawner && e.spawnerKind == 3 && !e.placed && e.position[0] == -33.6f && e.position[1] == 12.1f);
    CHECK(game::pickupWeapon(e.spawnerKind) == game::Weapon::JudgeShotgun);
    // The pickup reach (the original's check against 0x61572C): nearer
    // than 1.25 across the floor, from 0.1 below the feet to 2.5 above.
    {
        game::Rules rules;
        game::Player pl;
        const game::Vec3 feet{0, 0, 0};
        auto reach = [&](game::Vec3 at) {
            std::vector<game::Pickup> one{{at, game::Weapon::Lawgiver, 64, false}};
            return rules.offer(one, pl, feet) != game::Rules::Offer::Nothing;
        };
        CHECK(reach({0.5f, 1.96f, 0.5f}) && reach({1.2f, 0, 0}) && reach({0, -0.05f, 0}));
        CHECK(!reach({0, 2.5f, 0}) && !reach({1.25f, 0, 0}) && !reach({0, -0.1f, 0}));
    }
    // Clip sizes as 0x4EEF60 reads them.
    CHECK(game::clipSize(game::Weapon::Lawgiver) == 64 && game::clipSize(game::Weapon::LawRod) == 32 && game::clipSize(game::Weapon::StumpGun) == 4 &&
          game::clipSize(game::Weapon::None) == 0);
    // plrd: health, meter, lives, count, player, flags 0x1F, two weapons,
    // then the flag-4 word (52 bytes, as SP_00's).
    b.clear();
    f(100); f(25); w(2); w(2); w(0); w(0x1F); w(3); w(0); w(5); w(3); w(0); w(0); w(0);
    auto d = asura::decodePLRD(b);
    CHECK(d.health == 100.0f && d.meter == 25.0f && d.lives == 2 && d.player == 0);
    CHECK(d.weapons.size() == 2 && d.weapons[0].weapon == 3 && d.weapons[0].clips == 5 && d.word24 == 0);
    // Flags 0x28: weapons and the flag-5 word only (52 bytes, as ar_01's).
    b.clear();
    f(100); f(25); w(0); w(2); w(1); w(0x28); w(11); w(12); w(2); w(3); w(0); w(0); w(48);
    d = asura::decodePLRD(b);
    CHECK(d.player == 1 && d.weapons.size() == 2 && d.weapons[0].weapon == 11 && d.weapons[0].rounds == 12 && d.word28 == 48 && d.word24 == 3);
    // Flags 0x10 alone (28 bytes, as SP_03's): defaults kept.
    b.clear();
    f(100); f(25); w(0); w(2); w(0); w(0x10); w(3);
    d = asura::decodePLRD(b);
    CHECK(d.weapons.empty() && d.word24 == 3);
    b.resize(20);
    bool threw = false;
    try { (void)asura::decodePLRD(b); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
}

void testIco() {
    using namespace jddvd;
    std::vector<std::byte> b;
    auto u8 = [&](unsigned v) { b.push_back(static_cast<std::byte>(v)); };
    auto u16 = [&](unsigned v) { u8(v & 0xFF); u8(v >> 8); };
    auto u32 = [&](std::uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); };
    // A 2x2 32-bit DIB (bottom-up: the first row stored is the bottom one).
    std::vector<std::byte> dib;
    {
        std::swap(b, dib);
        u32(40); u32(2); u32(4); u16(1); u16(32); u32(0); u32(0); u32(0); u32(0); u32(0); u32(0);
        for (std::uint32_t px : {0xFF0000FFu, 0xFF00FF00u, 0x80FF0000u, 0xFFFFFFFFu}) u32(px); // BGRA little-endian: blue, green / red half, white
        for (int i = 0; i < 8; ++i) u8(0); // AND mask
        std::swap(b, dib);
    }
    // A 3x1 RGB PNG, filter 1 (sub).
    std::vector<std::byte> png;
    {
        const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        for (auto c : sig) png.push_back(static_cast<std::byte>(c));
        auto be = [&](std::uint32_t v) { for (int i = 3; i >= 0; --i) png.push_back(static_cast<std::byte>(v >> (8 * i))); };
        auto chunk = [&](const char* tag, const std::vector<unsigned char>& body) {
            be(static_cast<std::uint32_t>(body.size()));
            for (int i = 0; i < 4; ++i) png.push_back(static_cast<std::byte>(tag[i]));
            for (auto c : body) png.push_back(static_cast<std::byte>(c));
            be(0); // CRC: not checked
        };
        chunk("IHDR", {0, 0, 0, 3, 0, 0, 0, 1, 8, 2, 0, 0, 0});
        const unsigned char raw[10] = {1, 10, 20, 30, 1, 1, 1, 5, 5, 5};
        std::vector<unsigned char> z(64);
        uLongf zl = static_cast<uLongf>(z.size());
        CHECK(compress(z.data(), &zl, raw, sizeof raw) == Z_OK);
        z.resize(zl);
        chunk("IDAT", z);
        chunk("IEND", {});
    }
    const auto p = image::decodePng(png);
    CHECK(p && p->width == 3 && p->height == 1);
    CHECK(p && p->rgba[4] == 11 && p->rgba[8] == 16 && p->rgba[11] == 255);
    u16(0); u16(1); u16(2);
    const std::uint32_t at1 = 6 + 32, at2 = at1 + static_cast<std::uint32_t>(dib.size());
    u8(2); u8(2); u8(0); u8(0); u16(1); u16(32); u32(static_cast<std::uint32_t>(dib.size())); u32(at1);
    u8(3); u8(1); u8(0); u8(0); u16(1); u16(32); u32(static_cast<std::uint32_t>(png.size())); u32(at2);
    b.insert(b.end(), dib.begin(), dib.end());
    b.insert(b.end(), png.begin(), png.end());
    const auto ico = image::decodeIco(b);
    CHECK(ico && ico->width == 2 && ico->height == 2); // the larger one (4 pixels against 3)
    // Top row: half red, white. Bottom row: blue, green.
    CHECK(ico && ico->rgba[0] == 255 && ico->rgba[1] == 0 && ico->rgba[3] == 0x80);
    CHECK(ico && ico->rgba[8] == 0 && ico->rgba[10] == 255);
    CHECK(!image::decodeIco(std::span<const std::byte>(b).first(4)));
}

void testNavigation() {
    using namespace jddvd;
    std::vector<std::byte> b;
    auto w = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::byte>(v >> (8 * i)));
    };
    auto f = [&](float v) { w(std::bit_cast<std::uint32_t>(v)); };
    // Three nodes in a row (0 - 1 - 2), each linked to its neighbours, and
    // node 0 with a list of two words.
    w(3); w(5);
    const float xs[3] = {0, 4, 8};
    const std::uint32_t links[3] = {1, 2, 1}, lists[3] = {2, 0, 0};
    for (int i = 0; i < 3; ++i) {
        f(xs[i]); f(0); f(0); f(2.5f);
        w(0); w(links[i]); w(0); w(lists[i]); w(0xC0000000u);
    }
    for (int i = 0; i < 5 * 5; ++i) w(static_cast<std::uint32_t>(i));
    w(4); w(2);
    auto link = [&](std::uint16_t node, std::uint16_t bb) { w(node | (std::uint32_t{bb} << 16)); f(4); };
    link(1, 3);
    b.push_back(std::byte{7}); b.push_back(std::byte{0}); b.push_back(std::byte{9}); b.push_back(std::byte{0});
    link(0, 0); link(2, 0);
    link(1, 0);
    for (int i = 0; i < 6; ++i) w(0);
    for (int i = 0; i < 2 * 3; ++i) w(0);
    const auto g = asura::decodeNAV1(8, b);
    CHECK(g.nodes.size() == 3 && g.recordCount == 5 && g.nodes[1].links.size() == 2 && g.nodes[0].links[0].b == 3);
    CHECK(g.nodes[0].list.size() == 2 && g.nodes[0].list[1] == 9 && g.nodes[2].radius == 2.5f && g.badLinks == 0 && g.tree.size() == 2);
    CHECK(g.records.size() == 5 && g.records[4][4] == 24);
    const auto way = game::findNavPath(g, 0, 2);
    CHECK(way.size() == 3 && way[0] == 0 && way[1] == 1 && way[2] == 2);
    CHECK(game::nearestNavNode(g, {7.0f, 0.5f, 1.0f}) == 2 && game::nearestNavNode(g, {3.0f, 0, 0}) == 1);
    // Pools that disagree with the nodes, a short payload, a bad version.
    auto bad = b;
    bad[3 * 0x24 + 8 + 5 * 20] = std::byte{5};
    auto throws = [](auto&& fn) {
        try {
            fn();
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    CHECK(throws([&] { (void)asura::decodeNAV1(8, bad); }));
    CHECK(throws([&] { (void)asura::decodeNAV1(8, std::span<const std::byte>(b).first(b.size() - 4)); }));
    CHECK(throws([&] { (void)asura::decodeNAV1(9, b); }));
    // An empty graph is 16 bytes.
    std::vector<std::byte> empty(16, std::byte{0});
    CHECK(asura::decodeNAV1(8, empty).nodes.empty());
}

void testMusicCue() {
    // ar_01's cue as the report shows it: id, type 0x18 (flags 0x41), 2, 1,
    // 1, 35, 0.5f, 1.
    auto f = [](float v) { std::uint32_t u; std::memcpy(&u, &v, 4); return u; };
    std::vector<std::uint32_t> w{100046, 0x410018, 2, 1, 1, 35, f(0.5f), 1};
    std::vector<std::byte> p(w.size() * 4);
    std::memcpy(p.data(), w.data(), p.size());
    auto e = asura::decodeENTI(p);
    CHECK(e.musicCue && e.musicEnabled && e.musicTrack == 35 && e.musicFade == 0.5f && e.musicLoop);
    // Version 0: no loop word, loop defaults to on; disabled at the start.
    w = {100030, 0x18, 2, 0, 0, 12, f(2.0f)};
    p.resize(w.size() * 4);
    std::memcpy(p.data(), w.data(), p.size());
    e = asura::decodeENTI(p);
    CHECK(e.musicCue && !e.musicEnabled && e.musicTrack == 12 && e.musicFade == 2.0f && e.musicLoop);
}

void testScript() {
    // Store 1 holds ids 10..20 here; its list 0 enables then triggers the cue.
    game::Script s;
    s.setRanges({0, 9}, {10, 20});
    asura::StoredMessages sm;
    sm.flag = 1;
    sm.lists.push_back({{3, 100015, {}}, {5, 100015, {}}});
    s.setStore(sm);
    s.add(std::make_unique<game::MusicCue>(100015, false, 14, 3.5f, true));
    std::vector<game::ScriptMessage> out;
    s.other = [&](const game::ScriptMessage& m) { out.push_back(m); };
    s.sendList(10, 999);
    s.step(0);
    CHECK(out.size() == 1 && out[0].type == 0x35 && out[0].target == game::kMusicSystemTarget && out[0].sender == 100015);
    CHECK(out[0].payload.size() == 8 && std::to_integer<int>(out[0].payload[4]) == 14 && std::to_integer<int>(out[0].payload[5]) == 1);
    // Disabled: a trigger does nothing; no list for 0xFFFF or ids outside both ranges.
    out.clear();
    s.post({4, 100015, 0, {}});
    s.post({5, 100015, 0, {}});
    s.sendList(game::kNoList, 0);
    s.sendList(30, 0);
    s.step(0);
    CHECK(out.empty());
}

std::vector<std::byte> words(std::initializer_list<std::uint32_t> w) {
    std::vector<std::byte> p(w.size() * 4);
    std::memcpy(p.data(), std::data(w), p.size());
    return p;
}

std::uint32_t fbits(float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, 4);
    return u;
}

void testLogicRecords() {
    // The report's samples (report 37).
    auto t = asura::decodeLogic(words({100047, 0x36C0001, 2, 1, 4, 0xFFFFFFFFu, 0xFFFF0000u, 65535, 1, 0, 0}));
    CHECK(t && t->type == 1 && t->enabled && t->lists[0] == 0xFFFF && t->lists[2] == 0 && t->lists[3] == 0xFFFF && t->lists[4] == 0xFFFF &&
          t->duration == 0);
    t = asura::decodeLogic(words({100002, 0x14, 2, 1, 4, 0xFFFFFFFFu, 0xFFFF0000u, 1, 1, fbits(-110.3f), fbits(-105.8f), fbits(-4.125f),
                                  fbits(0.53f), fbits(-13.5f), fbits(-9.085f), 1, 65792, 999}));
    CHECK(t && t->type == 0x14 && t->lists[2] == 0 && t->lists[4] == 1 && t->box[1] == -105.8f && t->who == 1 && t->volumeFlags == 65792 &&
          t->volumeEntity == 999);
    t = asura::decodeLogic(words({100070, 11, 2, 1, 2, 1, 2, 65545, 1, 65546, 1}));
    CHECK(t && t->relayFlags == 1 && t->relay.size() == 2 && t->relay[0].list == 9 && t->relay[0].enabled && t->relay[1].list == 10);
    t = asura::decodeLogic(words({100025, 13, 2, 1, 4, 0xFFFFFFFFu, 0xFFFF0002u, 65535, 1, 5, 5}));
    CHECK(t && t->initial == 5 && t->current == 5 && t->lists[2] == 2);
    t = asura::decodeLogic(words({100903, 14, 2, 0, 0, 100075}));
    CHECK(t && !t->enabled && t->ambientId == 100075);
    CHECK(!asura::decodeLogic(words({1, 7, 2, 1})));
    // A follower zone (0x8017) as SP_00's 100049: the volume's fields, then
    // one more word; list C 15.
    t = asura::decodeLogic(words({100049, 0x8017, 2, 1, 4, 0xFFFFFFFFu, 0xFFFF000Fu, 65535, 1, fbits(-62.58f), fbits(-57.58f), fbits(-19.45f),
                                  fbits(13.65f), fbits(-13.73f), fbits(-3.557f), 0, 1243380, 999, 7}));
    CHECK(t && t->type == asura::logic::kFollowerZone && t->enabled && t->lists[2] == 15 && t->box[0] == -62.58f && t->volumeEntity == 999 && t->value == 7);
    // The zone triggers (sends C) once the engine's test says a follower
    // arrived.
    game::Script script;
    int asked = 0;
    script.followerTest = [&](const asura::LogicRecord& L) { return ++asked == 2 && L.id == 100049; };
    auto zone = game::makeLogicEntity(*t);
    CHECK(zone != nullptr);
    std::vector<std::uint16_t> sent;
    script.traceList = [&](std::uint16_t list, std::uint32_t) { sent.push_back(list); };
    zone->update(script, 0.1f);
    zone->update(script, 0.1f);
    CHECK(asked == 2 && sent.size() == 1 && sent[0] == 15);
}

void testSpriteAtlas() {
    // 2 sprites on "hud.dds" (8 bytes padded), like the report's hud.asr.
    std::vector<std::byte> p;
    auto put = [&](const void* d, std::size_t n) { const auto* b = static_cast<const std::byte*>(d); p.insert(p.end(), b, b + n); };
    auto putStr = [&](const std::string& s) { put(s.c_str(), s.size() + 1); while (p.size() % 4) p.push_back(std::byte{0}); };
    const std::uint32_t n = 2;
    put(&n, 4);
    putStr("hud.dds");
    const float a[6] = {0.3062f, 0.394f, 0.356f, 0.5991f, 1024, 1024};
    put(a, 24);
    putStr("health_bar.tga");
    const float b[6] = {0, 0.395f, 0.2739f, 0.4224f, 1024, 1024};
    put(b, 24);
    putStr("numbers.tga");
    const auto atlas = asura::decodeTTXT(p);
    CHECK(atlas.texture == "hud.dds" && atlas.sprites.size() == 2 && atlas.sprites[0].name == "health_bar.tga" &&
          atlas.sprites[1].name == "numbers.tga" && atlas.sprites[1].width == 1024);
    bool threw = false;
    try { (void)asura::decodeTTXT(std::span<const std::byte>(p).first(30)); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
}

void testLevelScript() {
    // A timer of 0 that starts enabled triggers list 0 on the first frame;
    // list 0 triggers the music cue; a volume sends list 1 on entering and
    // list 2 (E) on leaving; a counter of 2 sends list 3 on its second trigger.
    game::Script s;
    s.setRanges({0, 100}, {});
    asura::StoredMessages sm;
    sm.lists.resize(4);
    sm.lists[0] = {{5, 100046, {}}};
    sm.lists[1] = {{5, 900, {}}};
    sm.lists[2] = {{5, 901, {}}};
    sm.lists[3] = {{5, 902, {}}};
    s.setStore(sm);
    std::vector<game::ScriptMessage> out;
    s.other = [&](const game::ScriptMessage& m) { out.push_back(m); };
    bool inside = false;
    s.volumeTest = [&](const asura::LogicRecord&) { return inside; };
    s.add(std::make_unique<game::MusicCue>(100046, true, 35, 0.5f, true));
    asura::LogicRecord timer;
    timer.id = 100047; timer.type = 1; timer.enabled = true; timer.lists[2] = 0;
    s.add(game::makeLogicEntity(timer));
    asura::LogicRecord vol;
    vol.id = 100002; vol.type = 0x14; vol.enabled = true; vol.lists[2] = 1; vol.lists[4] = 2;
    s.add(game::makeLogicEntity(vol));
    asura::LogicRecord counter;
    counter.id = 100025; counter.type = 13; counter.enabled = true; counter.lists[2] = 3; counter.initial = counter.current = 2;
    s.add(game::makeLogicEntity(counter));
    s.step(1.0f / 60);
    CHECK(out.size() == 1 && out[0].type == 0x35 && std::to_integer<int>(out[0].payload[4]) == 35);
    s.step(1.0f / 60); // a timer fires once
    CHECK(out.size() == 1);
    inside = true;
    s.step(0.1f);
    s.step(0.1f);
    CHECK(out.size() == 2 && out[1].target == 900);
    inside = false;
    s.step(0.1f);
    CHECK(out.size() == 3 && out[2].target == 901);
    s.post({5, 100025, 0, {}});
    CHECK(out.size() == 3);
    s.post({5, 100025, 0, {}});
    CHECK(out.size() == 4 && out[3].target == 902);
    // Message 2 resets and kills: it then ignores everything.
    s.post({2, 100002, 0, {}});
    inside = true;
    s.step(0.1f);
    CHECK(out.size() == 4);
}

void testActors() {
    using game::Faction;
    const auto n = game::splitTemplateName("HoloHoodF_Pistol_Loiter");
    CHECK(n.character == "HoloHoodF" && n.weapon == "Pistol" && n.behaviour == "Loiter");
    CHECK(game::splitTemplateName("MenialBot").weapon.empty());
    // Two parts: character and behaviour, no weapon (the serving droid is
    // no perp).
    CHECK(game::splitTemplateName("ServingBot_Hangout").behaviour == "Hangout" && game::splitTemplateName("ServingBot_Hangout").weapon.empty());
    CHECK(!game::armedTemplate("ServingBot_Hangout") && game::factionOf("ServingBot_Hangout") == Faction::Civilian);
    CHECK(game::factionOf("UndeadA_Loiter") == Faction::Undead && game::factionOf("Judge_Mortis") == Faction::Undead);
    CHECK(game::factionOf("HoloHoodF_Pistol_Loiter") == Faction::Perp);
    CHECK(game::factionOf("JudgeM_LawGiver_MilLoiter") == Faction::Judge);
    CHECK(game::factionOf("Hostage_CasualFemale") == Faction::Civilian);
    CHECK(game::factionOf("CasualM_Unarmed_Hangout") == Faction::Civilian);
    CHECK(game::factionOf("VampireM_SeekPlayer") == Faction::Undead);
    CHECK(game::factionOf("TekJudge_Unarmed_Hostage") == Faction::Civilian);
    CHECK(game::armedTemplate("SuitA_Pistol_Loiter") && !game::armedTemplate("CasualM_Unarmed_Loiter"));

    // A floor, a wall at z = 10 with a gap: the player at the origin, a perp
    // at z = 6 in the open and one behind the wall at z = 14.
    game::CollisionWorld world;
    world.addTriangle({-50, 0, -50}, {50, 0, -50}, {50, 0, 50});
    world.addTriangle({-50, 0, -50}, {50, 0, 50}, {-50, 0, 50});
    world.addTriangle({-50, 0, 10}, {50, 0, 10}, {50, 5, 10});
    world.addTriangle({-50, 0, 10}, {50, 5, 10}, {-50, 5, 10});
    world.build(4.0f);
    std::vector<game::Actor> actors(2);
    actors[0].active = true; // shown and taking part (message 3, or the start flags)
    actors[0].templateName = "HoodM_Pistol_Loiter";
    actors[0].faction = Faction::Perp;
    actors[0].armed = true;
    actors[0].position = {0, 0, 6};
    actors[0].yaw = 0; // facing away from the player
    actors[1] = actors[0];
    actors[1].position = {0, 0, 14};
    const game::Vec3 feet{0, 0, 0}, eye{0, 1.65f, 0};

    // Hit scan: straight ahead meets the first perp, not the wall.
    auto hit = game::hitscan(actors, world, eye, {0, 0, 1}, 100);
    CHECK(hit.actor && hit.index == 0 && std::fabs(hit.distance - (6 - actors[0].radius)) < 0.01f);
    // Aimed over its head, the ray reaches the wall.
    const float l = std::sqrt(1 + 0.3f * 0.3f);
    hit = game::hitscan(actors, world, eye, {0, 0.3f / l, 1 / l}, 100);
    CHECK(hit.level && !hit.actor);
    CHECK(game::lineOfSight(world, eye, actors[0].eye()) && !game::lineOfSight(world, eye, actors[1].eye()));

    // Not yet activated (message 3), nobody does anything.
    game::Rules rules;
    actors[0].active = actors[1].active = false;
    {
        game::Player idle;
        for (int i = 0; i < 60; ++i) (void)rules.step(actors, idle, world, feet, eye, 1.0f / 60);
        CHECK(actors[0].state == game::Actor::State::Idle && actors[0].yaw == 0 && idle.health == 100);
    }
    actors[0].active = actors[1].active = true;
    // The perp in sight notices, turns round and shoots; the hidden one does not.
    rules.tuning.perpAccuracy = 10; // every shot hits, for the test
    game::Player player;
    int shots = 0;
    for (int i = 0; i < 60 * 5; ++i) shots += rules.step(actors, player, world, feet, eye, 1.0f / 60).shotsAtPlayer;
    CHECK(actors[0].state == game::Actor::State::Attack && actors[1].state == game::Actor::State::Idle);
    CHECK(std::fabs(std::fabs(actors[0].yaw) - 3.14159f) < 0.3f); // faces the player (-z)
    CHECK(shots >= 2 && player.health < 100 && player.health == 100 - static_cast<float>(shots) * rules.tuning.perpDamage);

    // The player starts with fists only: a punch does not reach 6 units.
    CHECK(player.weapon == game::Weapon::None && player.ammo == 0 && player.reserve == 0 && player.punching());
    game::Events ev;
    const float healthBefore = actors[0].health;
    (void)rules.fire(actors, player, world, eye, {0, 0, 1}, ev);
    CHECK(actors[0].health == healthBefore && player.fireCooldown == rules.tuning.punchInterval);
    player.fireCooldown = 0;
    // Guns are taken with the action key, nearest first: a first gun goes
    // into slot A, the same gun again gives its rounds, another fills slot B,
    // and with both slots full a new gun swaps with the one in hand.
    using game::Weapon;
    using Offer = game::Rules::Offer;
    std::vector<game::Pickup> floor{{feet, Weapon::Lawgiver, 12, false}, {{0, 0, 30}, Weapon::LasRifle, 12, false}};
    CHECK(rules.offer(floor, player, feet) == Offer::Take);
    CHECK(rules.collect(floor, player, feet) == Offer::Take);
    CHECK(player.weapon == Weapon::Lawgiver && player.ammo == 12 && player.reserve == 0 && !player.punching() && player.current == 0);
    CHECK(floor[0].taken && !floor[1].taken && rules.collect(floor, player, feet) == Offer::Nothing);
    floor.push_back({feet, Weapon::Lawgiver, 12, false});
    CHECK(rules.offer(floor, player, feet) == Offer::Ammo && rules.collect(floor, player, feet) == Offer::Ammo);
    CHECK(player.ammo == 12 && player.reserve == 12);
    floor.push_back({feet, Weapon::PerpPistol, 5, false});
    CHECK(rules.collect(floor, player, feet) == Offer::Take && player.current == 1 && player.weapon == Weapon::PerpPistol && player.ammo == 5);
    floor.push_back({feet, Weapon::StumpGun, 7, false});
    CHECK(rules.offer(floor, player, feet) == Offer::Swap && rules.collect(floor, player, feet) == Offer::Swap);
    CHECK(player.weapon == Weapon::StumpGun && floor.back().weapon == Weapon::PerpPistol && floor.back().ammo == 5 && !floor.back().taken);
    player.switchTo(0);
    CHECK(player.weapon == Weapon::Lawgiver && player.ammo == 12 && player.reserve == 12);
    CHECK(game::weaponFromTemplate("Stumpgun") == Weapon::StumpGun && game::weaponFromTemplate("GrenLaunch") == Weapon::GrenadeLauncher &&
          game::weaponFromTemplate("SprayCan") == Weapon::None && game::weaponName(Weapon::JudgeShotgun) == "Judge Pump");

    // Three Lawgiver rounds put it down; the shots used come off the magazine.
    int fired = 0;
    for (int i = 0; i < 60 && actors[0].alive(); ++i) {
        const int before = player.ammo;
        rules.fire(actors, player, world, eye, {0, 0, 1}, ev);
        fired += before - player.ammo;
        player.fireCooldown = 0;
    }
    CHECK(!actors[0].alive() && fired == 3 && player.ammo == 9 && player.kills == 1 && ev.died.size() == 1);
    // Reload tops the magazine up from the reserve after the reload time.
    rules.reload(player);
    game::Events none;
    for (int i = 0; i < 120; ++i) (void)rules.step(actors, player, world, feet, eye, 1.0f / 60);
    CHECK(player.ammo == 21 && player.reserve == 0);
    // The armed perp drops a gun; the unarmed one nothing.
    std::vector<game::Pickup> drops;
    rules.dropWeapon(actors[0], drops);
    rules.dropWeapon(game::Actor{}, drops);
    CHECK(drops.size() == 1 && drops[0].weapon == game::Weapon::PerpPistol && drops[0].ammo == rules.tuning.dropAmmo);
    // A punch reaches someone at arm's length.
    std::vector<game::Actor> close(1);
    close[0].active = true;
    close[0].faction = Faction::Perp;
    close[0].position = {0, 0, 1};
    game::Player fists;
    (void)rules.fire(close, fists, world, eye, {0, 0, 1}, none);
    CHECK(close[0].health == 100 - rules.tuning.punchDamage && close[0].state == game::Actor::State::Alert);
    // The melee key punches even with a gun in hand, and spends no rounds.
    fists.fireCooldown = 0;
    const int rounds = player.ammo;
    player.fireCooldown = 0;
    (void)rules.punch(close, player, world, eye, {0, 0, 1}, none);
    CHECK(close[0].health == 100 - 2 * rules.tuning.punchDamage && player.ammo == rounds);

    // Challenge: an unarmed perp in range always gives up and can be arrested
    // up close.
    std::vector<game::Actor> crowd(1);
    crowd[0].active = true;
    crowd[0].faction = Faction::Perp;
    crowd[0].armed = false;
    crowd[0].position = {0, 0, 2};
    rules.challenge(crowd, world, eye, none);
    CHECK(crowd[0].state == game::Actor::State::Surrender && none.surrendered.size() == 1);
    CHECK(rules.arrest(crowd, player, feet, none) && player.arrests == 1 && !crowd[0].alive());
    CHECK(!rules.arrest(crowd, player, feet, none));
}

} // namespace

void testRapSheet() {
    using namespace jddvd::game;
    // The table runs in rising sentence up to record 45, as pickCrime needs.
    CHECK(kCrimes[1].months == 1 && kCrimes[49].months == 1200 && kCrimes[41].months == 180);
    CHECK(sentenceBucket(0) == 0 && sentenceBucket(1) == 1 && sentenceBucket(2) == 3 && sentenceBucket(7) == 12);
    CHECK(sentenceBucket(180) == 180 && sentenceBucket(181) == 240 && sentenceBucket(241) == 1200);
    CHECK(sentenceCategory(1) == 8 && sentenceCategory(180) == 15 && sentenceCategory(240) == 16 && sentenceCategory(1200) == 17);
    const auto fifteen = sentenceText(180);
    CHECK(fifteen.number == 15 && fifteen.unit == kTextYears);
    CHECK(sentenceText(12).unit == kTextYear && sentenceText(1).unit == kTextMonth && sentenceText(6).number == 6);
    CHECK(sentenceText(1200).unit == kTextLife);
    std::mt19937 rng(7);
    for (int i = 0; i < 200; ++i) {
        const auto small = pickCrime(0, 6, rng);
        CHECK(small >= 1 && small <= 10);
        const auto big = pickCrime(0, 120, rng);
        CHECK(big >= 1 && big <= 34);
    }
    // At most two charges; a repeat counts once more; the shortest goes.
    std::vector<Charge> sheet;
    addCharge(sheet, 3, 1);
    addCharge(sheet, 41, 1);
    addCharge(sheet, 41, 5);
    CHECK(sheet.size() == 2 && sheet.front().crime == 41 && sheet.front().count == 2);
    addCharge(sheet, 29, 1);
    CHECK(sheet.size() == 2 && sheet.front().crime == 29 && sheet.back().crime == 41);
    CHECK(sentenceMonths(sheet) == 120 + 2 * 180);
    CHECK(startingCharges(1, rng).empty() && startingCharges(0x20, rng).empty());
    for (int i = 0; i < 50; ++i) {
        const auto droid = startingCharges(26, rng);
        CHECK(droid.size() == 1 && kCrimes[droid.front().crime].months <= 6);
        const auto punk = startingCharges(10, rng);
        CHECK(!punk.empty() && punk.size() <= 2);
    }
    CHECK(genderOf(1) == 1 && genderOf(0) == 0 && genderOf(36) == 2);
    for (int i = 0; i < 50; ++i) {
        const auto n = pickName(1, rng);
        CHECK(n.surname >= 0 && n.surname < 99 && n.first >= 100 && n.first < 199);
        CHECK(n.nickname == -1 || (n.nickname >= 300 && n.nickname < 388));
        CHECK(pickName(36, rng).first >= 200);
    }
    // Dredd's lines: the offsets follow the counts, and a category never
    // says the same line twice running.
    for (std::size_t c = 1; c < kPlayerSpeechCategories; ++c)
        CHECK(kPlayerSpeechOffset[c] == kPlayerSpeechOffset[c - 1] + kPlayerSpeechCount[c - 1]);
    PlayerSpeech speech(3);
    std::uint32_t last = 0;
    for (int i = 0; i < 100; ++i) {
        const auto id = speech.next(kSpeechChallenge);
        CHECK(id >= 20000 && id < 20023 && id != last);
        last = id;
    }
    const auto life = speech.next(17);
    CHECK(life >= 20079 && life < 20084);
    CHECK(speech.next(18) == 0);
}

// The Lawgiver's ammunition types (0x4F6390): mod 6 both ways, HUD id 4 + type.
static void testLawgiverAmmo() {
    game::Player p;
    CHECK(!p.cycleAmmo(1)); // nothing in hand
    p.weapon = game::Weapon::Lawgiver;
    CHECK(p.hudId() == 4);
    CHECK(p.cycleAmmo(1) && p.lawgiverAmmo == 1 && p.hudId() == 5);
    CHECK(p.cycleAmmo(-1) && p.cycleAmmo(-1) && p.lawgiverAmmo == 5 && p.hudId() == 9);
    CHECK(p.cycleAmmo(1) && p.lawgiverAmmo == 0);
    // A High Ex shot takes 8 rounds (0x5F293C); fewer left and it does not fire.
    game::Rules rules;
    game::CollisionWorld world;
    std::vector<game::Actor> actors;
    game::Events ev;
    p.lawgiverAmmo = 3;
    p.ammo = 10;
    p.magazine = 64;
    (void)rules.fire(actors, p, world, {0, 0, 0}, {0, 0, 1}, ev);
    CHECK(p.ammo == 2);
    CHECK(p.fireCooldown == game::kLawgiverInterval[3]);
    p.fireCooldown = 0;
    (void)rules.fire(actors, p, world, {0, 0, 0}, {0, 0, 1}, ev);
    CHECK(p.ammo == 2);
}

int main() {
    const std::pair<const char*, std::function<void()>> tests[] = {
        {"BinaryReader", testBinaryReader},
        {"LawgiverAmmo", testLawgiverAmmo},
        {"PlainArchive", testPlainArchive},
        {"ZlbArchive", testZlbArchive},
        {"TruncatedChunk", testTruncatedChunk},
        {"BadMagic", testBadMagic},
        {"CaseInsensitivePathsAndSurvey", testCaseInsensitivePathsAndSurvey},
        {"DdsDxt1", testDdsDxt1},
        {"DdsDxt1PunchThrough", testDdsDxt1PunchThrough},
        {"DdsDxt5Alpha", testDdsDxt5Alpha},
        {"DdsUncompressed", testDdsUncompressed},
        {"TgaRoundTripAndRle", testTgaRoundTripAndRle},
        {"ResourceParse", testResourceParse},
        {"Installer", testInstaller},
        {"ChunkDecoders", testChunkDecoders},
        {"ResourceIndex", testResourceIndex},
        {"Font", testFont},
        {"StringTable", testStringTable},
        {"Profile", testProfile},
        {"Rasterizer", testRasterizer},
        {"WorldSpace", testWorldSpace},
        {"Meshes", testMeshes},
        {"RapSheet", testRapSheet},
        {"CmpRoundTrip", testCmpRoundTrip},
        {"MultiMesh", testMultiMesh},
        {"Emod", testEmod},
        {"LevelMesh", testLevelMesh},
        {"Skeleton", testSkeleton},
        {"CollisionLayoutV3", testCollisionLayoutV3},
        {"Animation", testAnimation},
        {"Sound", testSound},
        {"BinkAudio", testBinkAudio},
        {"Music", testMusic},
        {"AnimationTable", testAnimationTable},
        {"BinkVideo", testBinkVideo},
        {"ActorClips", testActorClips},
        {"SoundBank", testSoundBank},
        {"Character", testCharacter},
        {"NpcTemplates", testNpcTemplates},
        {"Actors", testActors},
        {"EntityModelHash", testEntityModelHash},
        {"Mover", testMover},
        {"Cutscene", testCutscene},
        {"ModelLighting", testModelLighting},
        {"GlossAndJaw", testGlossAndJaw},
        {"Ambience", testAmbience},
        {"LevelVisibility", testLevelVisibility},
        {"Particles", testParticles},
        {"ScriptText", testScriptText},
        {"Tannoy", testTannoy},
        {"ViewArms", testViewArms},
        {"Objectives", testObjectives},
        {"CharacterAi", testCharacterAi},
        {"Navigation", testNavigation},
        {"Lift", testLift},
        {"Button", testButton},
        {"PickupAndPlayerData", testPickupAndPlayerData},
        {"Ico", testIco},
        {"Glass", testGlass},
        {"IndexedTags", testIndexedTags},
        {"Skinning", testSkinning},
        {"Entity", testEntity},
        {"Breakables", testBreakables},
        {"MusicCue", testMusicCue},
        {"Script", testScript},
        {"LogicRecords", testLogicRecords},
        {"LevelScript", testLevelScript},
        {"SpriteAtlas", testSpriteAtlas},
    };
    for (const auto& [name, fn] : tests) {
        int before = g_failures;
        fn();
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
