// Minimal self-contained test runner (no external framework needed on CI).
// All test data is synthetic - no original game files are used or required.

#include "core/BinaryReader.hpp"
#include "core/FileSystem.hpp"
#include "formats/DataSurvey.hpp"
#include "formats/asura/AsuraArchive.hpp"
#include "formats/asura/Resources.hpp"
#include "formats/image/Image.hpp"
#include "install/Installer.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <zlib.h>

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

} // namespace

int main() {
    const std::pair<const char*, std::function<void()>> tests[] = {
        {"BinaryReader", testBinaryReader},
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
    };
    for (const auto& [name, fn] : tests) {
        int before = g_failures;
        fn();
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
