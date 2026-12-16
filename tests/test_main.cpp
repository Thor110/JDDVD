// Minimal self-contained test runner (no external framework needed on CI).
// All test data is synthetic - no original game files are used or required.

#include "core/BinaryReader.hpp"
#include "core/FileSystem.hpp"
#include "formats/DataSurvey.hpp"
#include "formats/asura/AsuraArchive.hpp"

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

} // namespace

int main() {
    const std::pair<const char*, std::function<void()>> tests[] = {
        {"BinaryReader", testBinaryReader},
        {"PlainArchive", testPlainArchive},
        {"ZlbArchive", testZlbArchive},
        {"TruncatedChunk", testTruncatedChunk},
        {"BadMagic", testBadMagic},
        {"CaseInsensitivePathsAndSurvey", testCaseInsensitivePathsAndSurvey},
    };
    for (const auto& [name, fn] : tests) {
        int before = g_failures;
        fn();
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
