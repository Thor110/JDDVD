// asura-tool: inspect Rebellion Asura containers from a legally owned install.
//
//   asura-tool survey     <game dir>            summarise extensions + magic bytes
//   asura-tool info       <file>                container kind and chunk tag counts
//   asura-tool chunks     <file>                list every chunk with a name hint
//   asura-tool decompress <file> <out>          write inflated AsuraZlb contents
//   asura-tool extract    <file> <out dir>      dump each chunk to NNNN_TAG.bin
//   asura-tool scan       <game dir>            chunk tag histogram across all files
//   asura-tool tags       <game dir> [TAG]      per-tag versions, sizes, hex samples, embedded file types
//   asura-tool resources  <file>                list RSCF resources (name, type, size, data type)
//   asura-tool extract-resources <file> <dir>   write RSCF resources out under their own names
//   asura-tool texture    <in.dds|tga> [out.tga] decode an image, print its format, optionally export
//   asura-tool install    <source> <dest>       import game data from a game folder or disc you own
//   asura-tool report     <game dir> <out.txt>  run everything above, write one text file to share
//   asura-tool list       <game dir>            every RSCF resource (type, size, name)
//   asura-tool export     <game dir> <out> [textures|sounds|models|levels|all]  TGA / WAV / OBJ
//   asura-tool validate   <game dir>            run every chunk decoder over all data

#include "core/BinaryReader.hpp"
#include "core/FileSystem.hpp"
#include "formats/DataSurvey.hpp"
#include "formats/asura/AsuraArchive.hpp"
#include "formats/asura/Chunks.hpp"
#include "formats/asura/Cmp.hpp"
#include "formats/asura/Collision.hpp"
#include "formats/asura/Chunks.hpp"
#include "formats/asura/LevelMesh.hpp"
#include "formats/asura/Skeleton.hpp"
#include "formats/bink/Bink.hpp"
#include "formats/bink/BinkVideo.hpp"
#include "formats/asura/Animation.hpp"
#include "formats/asura/Sound.hpp"
#include "formats/asura/Entity.hpp"
#include "formats/asura/Particles.hpp"
#include "formats/asura/Cutscene.hpp"
#include "formats/asura/Logic.hpp"
#include "game/Script.hpp"
#include "game/Lift.hpp"
#include "formats/asura/Npc.hpp"
#include "game/CharacterNames.hpp"
#include "formats/asura/SoundBank.hpp"
#include "formats/asura/Tannoy.hpp"
#include "formats/asura/Objectives.hpp"
#include "game/Weapons.hpp"
#include "formats/asura/CharacterAi.hpp"
#include "game/ActorClips.hpp"
#include "game/Music.hpp"
#include "game/Skinning.hpp"
#include "formats/asura/Lights.hpp"
#include "formats/asura/Visibility.hpp"
#include "formats/asura/Navigation.hpp"
#include "game/Navigation.hpp"
#include "formats/asura/Mesh.hpp"
#include "formats/asura/ResourceIndex.hpp"
#include "formats/asura/Resources.hpp"
#include "formats/image/Image.hpp"
#include "install/Installer.hpp"

#include <algorithm>
#include <bit>
#include <array>
#include <cctype>
#include <chrono>
#include <fstream>
#include <cmath>
#include <cstring>
#include <set>
#include <optional>
#include <span>
#include <cstdint>

#include <cstdio>
#include <exception>
#include <format>
#include <map>
#include <tuple>
#include <string>
#include <vector>
#include <utility>

using namespace jddvd;
namespace stdfs = std::filesystem;

namespace {

std::FILE* g_out = stdout; // the report command redirects all output to a file
void print(const std::string& s) { std::fwrite(s.data(), 1, s.size(), g_out); }

std::string humanSize(std::uint64_t bytes) {
    const char* units[] = {"B", "KiB", "MiB", "GiB"};
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1024.0 && u < 3) { v /= 1024.0; ++u; }
    return std::format("{:.1f} {}", v, units[u]);
}

asura::Archive loadFile(const stdfs::path& path) {
    auto bytes = fs::readFile(path);
    if (!bytes) throw std::runtime_error("cannot read " + path.string());
    return asura::load(*bytes);
}

int cmdSurvey(const stdfs::path& root) {
    auto report = survey::run(root);
    print(std::format("{} files, {}, {} Asura containers\n\n", report.totalFiles,
                      humanSize(report.totalBytes), report.asuraFiles));
    auto dump = [](const char* title, const std::map<std::string, survey::Bucket>& m) {
        print(std::format("== {} ==\n", title));
        for (const auto& [key, b] : m) {
            print(std::format("  {:<22} {:>6} files {:>12}   e.g. {}\n", key, b.files, humanSize(b.bytes),
                              b.examples.empty() ? "" : b.examples.front()));
        }
        print("\n");
    };
    dump("by extension", report.byExtension);
    dump("by leading bytes", report.byMagic);
    return 0;
}

int cmdInfo(const stdfs::path& file) {
    auto raw = fs::readFile(file);
    if (!raw) throw std::runtime_error("cannot read " + file.string());
    auto a = asura::load(*raw);
    print(std::format("kind:          {}\nstored size:   {}\ninflated size: {}\nchunks:        {}\n",
                      asura::toString(a.kind), a.storedSize, a.data.size(), a.chunks.size()));
    std::map<std::string, std::pair<int, std::uint64_t>> tags;
    for (const auto& c : a.chunks) {
        auto& t = tags[c.tagString()];
        ++t.first;
        t.second += c.size;
    }
    for (const auto& [tag, t] : tags) print(std::format("  {}  x{:<5} {}\n", tag, t.first, humanSize(t.second)));
    if (!a.warning.empty()) print(std::format("warning: {}\n", a.warning));
    return 0;
}

int cmdChunks(const stdfs::path& file) {
    auto a = loadFile(file);
    print(std::format("{:>5}  {:>10}  {:4}  {:>10}  {:>4}  {:>10}  hint\n", "#", "offset", "tag", "size", "ver", "unknown"));
    for (std::size_t i = 0; i < a.chunks.size(); ++i) {
        const auto& c = a.chunks[i];
        print(std::format("{:>5}  0x{:08X}  {:4}  {:>10}  {:>4}  0x{:08X}  {}\n", i, c.offset, c.tagString(),
                          c.size, c.version, c.unknown, c.hint()));
    }
    if (!a.warning.empty()) print(std::format("warning: {}\n", a.warning));
    return 0;
}

int cmdDecompress(const stdfs::path& file, const stdfs::path& out) {
    auto bytes = fs::readFile(file);
    if (!bytes) throw std::runtime_error("cannot read " + file.string());
    auto data = asura::decompressZlb(*bytes);
    if (!fs::writeFile(out, data)) throw std::runtime_error("cannot write " + out.string());
    print(std::format("{} -> {} ({} bytes)\n", file.string(), out.string(), data.size()));
    return 0;
}

int cmdExtract(const stdfs::path& file, const stdfs::path& outDir) {
    auto a = loadFile(file);
    for (std::size_t i = 0; i < a.chunks.size(); ++i) {
        const auto& c = a.chunks[i];
        std::string tag = c.tagString();
        for (char& ch : tag) if (!std::isalnum(static_cast<unsigned char>(ch))) ch = '_';
        auto path = outDir / std::format("{:04}_{}.bin", i, tag);
        // Write header + payload so offsets inside the dump match the original chunk.
        auto whole = std::span<const std::byte>(a.data).subspan(c.offset, c.size);
        if (!fs::writeFile(path, whole)) throw std::runtime_error("cannot write " + path.string());
    }
    print(std::format("extracted {} chunks to {}\n", a.chunks.size(), outDir.string()));
    return 0;
}

int cmdScan(const stdfs::path& root) {
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> tags; // count, files
    std::uint64_t ok = 0, failed = 0;
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        auto prefix = fs::readFilePrefix(it->path(), 8).value_or(std::vector<std::byte>{});
        if (asura::detect(prefix) == asura::ContainerKind::Unknown) continue;
        try {
            auto a = loadFile(it->path());
            std::map<std::string, int> seen;
            for (const auto& c : a.chunks) ++seen[c.tagString()];
            for (const auto& [tag, n] : seen) { tags[tag].first += n; ++tags[tag].second; }
            ++ok;
        } catch (const std::exception& e) {
            ++failed;
            print(std::format("  FAIL {}: {}\n", stdfs::relative(it->path(), root, ec).generic_string(), e.what()));
        }
    }
    print(std::format("parsed {} containers, {} failed\n\n{:4}  {:>8}  {:>6}\n", ok, failed, "tag", "chunks", "files"));
    for (const auto& [tag, t] : tags) print(std::format("{:4}  {:>8}  {:>6}\n", tag, t.first, t.second));
    return failed ? 1 : 0;
}

template <class Fn> void forEachContainer(const stdfs::path& root, Fn&& fn) {
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        auto prefix = fs::readFilePrefix(it->path(), 8).value_or(std::vector<std::byte>{});
        const auto kind = asura::detect(prefix);
        if (kind == asura::ContainerKind::Unknown) continue;
        try {
            fn(it->path(), loadFile(it->path()));
        } catch (const std::exception&) {
        }
    }
}

// Statistics for one 32-bit field position across every chunk of a tag. The
// classification lets a single report answer "is this a count, a size, a
// float, a constant?" without anyone shipping game files around.
struct FieldStats {
    std::uint64_t seen = 0, floatLike = 0, sizeOfRest = 0, sizeOfPayload = 0, zero = 0;
    std::uint32_t minV = UINT32_MAX, maxV = 0;
    std::set<std::uint32_t> distinct; // capped
    float minF = 0, maxF = 0;
    bool anyF = false;

    void add(std::uint32_t v, std::size_t off, std::size_t payloadSize) {
        ++seen;
        minV = std::min(minV, v);
        maxV = std::max(maxV, v);
        if (distinct.size() < 65) distinct.insert(v);
        if (v == 0) ++zero;
        if (v == payloadSize - off - 4) ++sizeOfRest;
        if (v == payloadSize) ++sizeOfPayload;
        float f;
        std::memcpy(&f, &v, 4);
        const float a = std::fabs(f);
        if (v == 0 || (std::isfinite(f) && a > 1e-4f && a < 1e6f && v > 0x00FFFFFF)) {
            ++floatLike;
            if (v) {
                if (!anyF) { minF = maxF = f; anyF = true; }
                minF = std::min(minF, f);
                maxF = std::max(maxF, f);
            }
        }
    }
    std::string describe() const {
        const auto n = static_cast<double>(seen);
        auto pct = [](std::uint64_t v) { return static_cast<double>(v); };
        const std::string distinctStr = distinct.size() > 64 ? ">64" : std::to_string(distinct.size());
        if (distinct.size() == 1) return std::format("const {} (0x{:X})", minV, minV);
        if (pct(sizeOfRest) >= n * 0.9) return "SIZE of remaining payload";
        if (pct(sizeOfPayload) >= n * 0.9) return "SIZE of payload";
        if (anyF && pct(floatLike) >= n * 0.9 && maxV > 0x00FFFFFF)
            return std::format("float {:.4g}..{:.4g} ({} distinct, {}% zero)", minF, maxF, distinctStr, static_cast<int>(100 * zero / seen));
        if (maxV < 0x10000)
            return std::format("int {}..{} ({} distinct, {}% zero)", minV, maxV, distinctStr, static_cast<int>(100 * zero / seen));
        return std::format("u32 0x{:X}..0x{:X} ({} distinct)", minV, maxV, distinctStr);
    }
};

int cmdTags(const stdfs::path& root, const std::string& only, std::size_t maxSamples = 0, std::size_t hexBytes = 0,
            bool fieldStats = false) {
    if (!maxSamples) maxSamples = only.empty() ? 2 : 12;
    if (!hexBytes) hexBytes = only.empty() ? 32 : 64;
    struct Sample { std::string file, hint, hex; std::size_t size; };
    struct Stats {
        std::uint64_t count = 0, minSize = UINT64_MAX, maxSize = 0;
        std::map<std::uint32_t, std::uint64_t> versions;
        std::map<std::string, std::uint64_t> magics;
        std::vector<Sample> samples;
        std::map<std::uint32_t, std::array<FieldStats, 16>> fieldsByVersion;
    };
    std::map<std::string, Stats> tags;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        std::error_code ec;
        const auto rel = stdfs::relative(path, root, ec).generic_string();
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            if (!only.empty() && tag != only) continue;
            auto& s = tags[tag];
            ++s.count;
            s.minSize = std::min<std::uint64_t>(s.minSize, c.payload.size());
            s.maxSize = std::max<std::uint64_t>(s.maxSize, c.payload.size());
            ++s.versions[c.version];
            // Look for known file signatures at small offsets inside the payload.
            for (std::size_t off = 0; off < std::min<std::size_t>(c.payload.size(), 512); off += 4)
                if (auto m = asura::sniffMagic(c.payload.subspan(off)); !m.empty() && m != "BMP?" && m != "TGA?") {
                    ++s.magics[std::format("{}@{}", m, off)];
                    break;
                }
            if (fieldStats) {
                auto& fields = s.fieldsByVersion[c.version];
                for (std::size_t f = 0; f < fields.size() && (f + 1) * 4 <= c.payload.size(); ++f) {
                    std::uint32_t v;
                    std::memcpy(&v, c.payload.data() + f * 4, 4);
                    fields[f].add(v, f * 4, c.payload.size());
                }
            }
            if (s.samples.size() < maxSamples)
                s.samples.push_back({rel, c.hint(), asura::hexPreview(c.payload, hexBytes), c.payload.size()});
        }
    });
    for (const auto& [tag, s] : tags) {
        print(std::format("== {} == {} chunks, payload {}..{} bytes, versions:", tag, s.count, s.minSize, s.maxSize));
        for (const auto& [v, n] : s.versions) print(std::format(" v{}x{}", v, n));
        print("\n");
        if (!s.magics.empty()) {
            print("   embedded:");
            for (const auto& [m, n] : s.magics) print(std::format(" {}x{}", m, n));
            print("\n");
        }
        for (const auto& [ver, fields] : s.fieldsByVersion) {
            print(std::format("   fields (v{}):\n", ver));
            for (std::size_t f = 0; f < fields.size(); ++f) {
                if (!fields[f].seen) break;
                print(std::format("     +0x{:02X} [{:>5}/{}] {}\n", f * 4, fields[f].seen, s.count, fields[f].describe()));
            }
        }
        for (const auto& smp : s.samples)
            print(std::format("   {} [{}] \"{}\"\n     {}\n", smp.file, smp.size, smp.hint, smp.hex));
    }
    return 0;
}

int cmdResources(const stdfs::path& file, std::size_t maxLines = SIZE_MAX) {
    std::size_t lines = 0;
    auto a = loadFile(file);
    std::size_t ok = 0, bad = 0;
    std::map<std::uint32_t, std::uint64_t> types;
    for (std::size_t i = 0; i < a.chunks.size(); ++i) {
        const auto& c = a.chunks[i];
        if (c.tagString() != "RSCF") continue;
        auto res = asura::parseResource(c);
        if (!res.resource) {
            ++bad;
            if (lines++ < maxLines) print(std::format("{:>5}  MISMATCH ({}): {}\n", i, res.error, asura::hexPreview(c.payload, 48)));
            continue;
        }
        ++ok;
        const auto& r = *res.resource;
        ++types[r.type];
        auto kind = asura::sniffMagic(r.data);
        if (lines++ < maxLines) print(std::format("{:>5}  v{} type {:>3} unk 0x{:08X} {:>9}  {:<5} {}\n", i, c.version, r.type, r.unknown,
                          r.data.size(), kind.empty() ? "-" : kind, r.name));
    }
    print(std::format("\n{} RSCF parsed, {} did not fit the layout\n", ok, bad));
    for (const auto& [t, n] : types) print(std::format("  type {}: {}\n", t, n));
    return bad ? 1 : 0;
}

std::string stemFromName(const std::string& name) {
    auto slash = name.find_last_of("\\/");
    std::string stem = slash == std::string::npos ? name : name.substr(slash + 1);
    if (auto dot = stem.find_last_of('.'); dot != std::string::npos) stem.resize(dot);
    return stem.empty() ? "mesh" : stem;
}

std::string safeRelativePath(std::string name) {
    std::replace(name.begin(), name.end(), '\\', '/');
    std::string out;
    std::size_t start = 0;
    while (start <= name.size()) {
        auto end = name.find('/', start);
        if (end == std::string::npos) end = name.size();
        std::string part = name.substr(start, end - start);
        start = end + 1;
        if (part.empty() || part == "." || part == "..") continue;
        for (char& ch : part) if (ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') ch = '_';
        out += (out.empty() ? "" : "/") + part;
    }
    return out.empty() ? "unnamed" : out;
}

int cmdExtractResources(const stdfs::path& file, const stdfs::path& outDir) {
    auto a = loadFile(file);
    std::size_t written = 0, bad = 0;
    std::set<std::string> used;
    for (std::size_t i = 0; i < a.chunks.size(); ++i) {
        if (a.chunks[i].tagString() != "RSCF") continue;
        auto res = asura::parseResource(a.chunks[i]);
        if (!res.resource) { ++bad; continue; }
        std::string rel = safeRelativePath(res.resource->name);
        if (!used.insert(fs::toLower(rel)).second) rel += std::format(".{}", i);
        if (!fs::writeFile(outDir / rel, res.resource->data)) throw std::runtime_error("cannot write " + rel);
        ++written;
    }
    print(std::format("wrote {} resources to {} ({} skipped: layout mismatch)\n", written, outDir.string(), bad));
    return 0;
}

int cmdTexture(const stdfs::path& in, const stdfs::path* out) {
    auto bytes = fs::readFile(in);
    if (!bytes) throw std::runtime_error("cannot read " + in.string());
    auto img = image::decodeAuto(*bytes);
    print(std::format("{}: {}x{} {} ({} mips)\n", in.filename().string(), img.width, img.height, img.sourceFormat, img.mipLevels));
    if (out) {
        if (!fs::writeFile(*out, image::encodeTga(img))) throw std::runtime_error("cannot write " + out->string());
        print(std::format("wrote {}\n", out->string()));
    }
    return 0;
}

int cmdInstall(const stdfs::path& source, const stdfs::path& dest) {
    auto info = install::inspect(source);
    print(std::format("source: {}\n", info.description));
    if (info.kind != install::SourceKind::GameFolder) return 1;
    auto r = install::run(info, dest, [](const std::string& rel, std::uint64_t i, std::uint64_t total) {
        print(std::format("\r[{}/{}] {:<70.70}", i + 1, total, rel));
        std::fflush(stdout);
    });
    print(std::format("\ncopied {} ({} MiB), {} unchanged, {} non-data skipped, {} errors\n", r.copied, r.bytes >> 20,
                      r.unchanged, r.skipped, r.errors.size()));
    for (const auto& e : r.errors) print("  " + e + "\n");
    return r.errors.empty() ? 0 : 1;
}

void hexBlock(std::span<const std::byte> data, std::size_t maxBytes, const std::string& indent = "  ") {
    for (std::size_t off = 0; off < std::min(maxBytes, data.size()); off += 16) {
        auto line = data.subspan(off, std::min<std::size_t>(16, data.size() - off));
        std::string ascii;
        for (auto b : line) {
            auto c = std::to_integer<unsigned char>(b);
            ascii += (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '.';
        }
        print(std::format("{}{:04X}  {:<47}  {}\n", indent, off, asura::hexPreview(line, 16), ascii));
    }
}

const char* typeName(std::uint32_t t) {
    switch (t) {
        case 2: return "texture";
        case 3: return "sound";
        default: return "unknown";
    }
}

int cmdList(const stdfs::path& root) {
    asura::ResourceIndex index;
    index.build(root);
    for (const auto& e : index.entries())
        print(std::format("{:<8} {:>9}  {}\n", typeName(e.type) == std::string("unknown") ? std::format("type{}", e.type) : typeName(e.type),
                          e.dataSize, e.name));
    print(std::format("\n{} unique resources in {} containers ({} duplicates, {} errors)\n", index.entries().size(),
                      index.containersScanned(), index.duplicates(), index.errors().size()));
    for (const auto& err : index.errors()) print("  " + err + "\n");
    return index.errors().empty() ? 0 : 1;
}

std::string meshToObj(const asura::Mesh& m, const std::string& name) {
    const char* kind = m.kind == asura::Mesh::Kind::Skinned ? "skinned" : m.kind == asura::Mesh::Kind::Multi ? "multi-part" : "rigid";
    std::string out = std::format("# {} ({} mesh) exported by asura-tool\no {}\n", name, kind, stemFromName(name));
    for (const auto& v : m.vertices) out += std::format("v {} {} {}\n", v.pos[0], v.pos[1], v.pos[2]);
    for (const auto& v : m.vertices) out += std::format("vt {} {}\n", v.uv[0], 1.0f - v.uv[1]);
    for (const auto& v : m.vertices) out += std::format("vn {} {} {}\n", v.normal[0], v.normal[1], v.normal[2]);
    for (const auto& t : m.triangles())
        out += std::format("f {0}/{0}/{0} {1}/{1}/{1} {2}/{2}/{2}\n", t[0] + 1, t[1] + 1, t[2] + 1);
    return out;
}

std::string emodToObj(const asura::Emod& e, const std::string& name) {
    std::string out = std::format("# {} level structure (EMOD, {} objects) exported by asura-tool\n", name, e.objects.size());
    std::size_t base = 1;
    for (const auto& o : e.objects) {
        out += std::format("o {}\n", o.name.empty() ? std::string("unnamed") : o.name);
        for (const auto& v : o.mesh.vertices) out += std::format("v {} {} {}\n", v[0], v[1], v[2]);
        for (const auto& p : o.mesh.polygons) {
            if (p[3] == 0xFFFF) out += std::format("f {} {} {}\n", p[0] + base, p[1] + base, p[2] + base);
            else out += std::format("f {} {} {} {}\n", p[0] + base, p[1] + base, p[2] + base, p[3] + base);
        }
        base += o.mesh.vertices.size();
    }
    return out;
}

int cmdExport(const stdfs::path& root, const stdfs::path& outDir, const std::string& what) {
    asura::ResourceIndex index;
    index.build(root);
    std::size_t textures = 0, sounds = 0, models = 0, raw = 0, failed = 0;
    for (const auto& e : index.entries()) {
        const bool isTex = e.isTexture(), isSnd = e.isSound(), isMesh = e.isMesh();
        if (what == "textures" && !isTex) continue;
        if (what == "sounds" && !isSnd) continue;
        if (what == "models" && !isMesh) continue;
        if (what == "levels") break;
        auto data = asura::ResourceIndex::readData(e);
        if (!data) { ++failed; continue; }
        stdfs::path rel = safeRelativePath(e.name);
        try {
            if (isTex) {
                rel.replace_extension(".tga");
                if (!fs::writeFile(outDir / rel, image::encodeTga(image::decodeAuto(*data)))) throw std::runtime_error("write failed");
                ++textures;
            } else if (isSnd) {
                rel.replace_extension(".wav");
                if (!fs::writeFile(outDir / rel, *data)) throw std::runtime_error("write failed");
                ++sounds;
            } else if (isMesh) {
                rel = stdfs::path("models") / rel;
                rel += ".obj";
                const auto obj = meshToObj(asura::decodeMesh(e.id, *data), e.name);
                if (!fs::writeFile(outDir / rel, asBytes(obj))) throw std::runtime_error("write failed");
                ++models;
            } else {
                rel = stdfs::path(std::format("type{}_id{}", e.type, e.id)) / rel;
                rel += ".bin";
                if (!fs::writeFile(outDir / rel, *data)) throw std::runtime_error("write failed");
                ++raw;
            }
        } catch (const std::exception& ex) {
            ++failed;
            print(std::format("  FAIL {}: {}\n", e.name, ex.what()));
        }
    }
    std::size_t levels = 0;
    if (what == "all" || what == "levels") {
        for (const auto& c : index.chunks()) {
            if (c.chunkTag != "EMOD") continue;
            try {
                auto data = asura::ResourceIndex::readData(c);
                if (!data) throw std::runtime_error("read failed");
                const auto stem = c.container.stem().string();
                const auto obj = emodToObj(asura::decodeEMOD(*data), c.container.filename().string());
                if (!fs::writeFile(outDir / "levels" / (stem + ".obj"), asBytes(obj))) throw std::runtime_error("write failed");
                ++levels;
            } catch (const std::exception& ex) {
                ++failed;
                print(std::format("  FAIL {}: {}\n", c.name, ex.what()));
            }
        }
    }
    print(std::format("exported {} textures (TGA), {} sounds (WAV), {} models (OBJ), {} levels (OBJ), {} other (raw) to {}; {} failed\n",
                      textures, sounds, models, levels, raw, outDir.string(), failed));
    return failed ? 1 : 0;
}

// Runs every chunk decoder over every chunk in the install and reports how
// many fit exactly - this is what turns a layout hypothesis into a fact.
int cmdValidate(const stdfs::path& root) {
    struct Result { std::uint64_t ok = 0, fail = 0; std::vector<std::string> examples; };
    std::map<std::string, Result> results; // "TAG vN"
    std::uint64_t texOk = 0, texFail = 0, sndOk = 0, sndFail = 0;
    std::vector<std::string> texErrors;
    struct MeshResult {
        std::uint64_t ok = 0, fail = 0, relative = 0, absolute = 0;
        std::map<std::size_t, std::uint64_t> trailing;
        std::vector<std::string> examples;
    };
    std::map<std::uint32_t, MeshResult> meshResults;
    std::map<std::string, std::uint64_t> otherKinds;
    std::uint64_t envOk = 0, envFail = 0;
    std::vector<std::string> envNotes;
    std::map<std::string, int> hskn;
    std::map<int, int> bodyLayouts;
    std::vector<std::string> hsknNotes;
    struct AnimSize { std::uint32_t rot, pos, extra; std::size_t bytes; };
    std::vector<AnimSize> anims;
    std::size_t animsWithStatic = 0, animsUndecoded = 0;
    std::map<std::string, int> animTrailing;
    std::size_t soundNames = 0, emitters = 0;

    std::vector<std::string> skyNotes;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            std::string err;
            bool known = true;
            try {
                if (tag == "TEXT") (void)asura::decodeTEXT(c);
                else if (tag == "SKYB") {
                    const auto sky = asura::decodeSKYB(c);
                    std::string n = std::format("{}: colour {:.0f} {:.0f} {:.0f}, unknown {:.4g}, flag {}, name '{}'",
                                                path.filename().string(), sky.colour[0], sky.colour[1], sky.colour[2], sky.unknown,
                                                sky.flag, sky.name);
                    for (const auto& f : sky.faces) n += "\n        " + (f.empty() ? std::string("(none)") : f);
                    skyNotes.push_back(std::move(n));
                }
                else if (tag == "LITE") (void)asura::decodeLITE(c.version, c.payload);
                else if (tag == "MLIN") (void)asura::decodeMLIN(c.version, c.payload);
                else if (tag == "TXFL") (void)asura::decodeTXFL(c);
                else if (tag == "MTRL") (void)asura::decodeMTRL(c);
                else if (tag == "HSBB") (void)asura::decodeHSBB(c);
                else if (tag == "SMSG") (void)asura::decodeSMSG(c);
                else if (tag == "ATBL") (void)asura::decodeATBL(c);
                else if (tag == "RSFL") (void)asura::decodeRSFL(c);
                else if (tag == "FONT") (void)asura::decodeFONT(c);
                else if (tag == "EMOD") (void)asura::decodeEMOD(c.payload);
                else if (tag == "SHAP") (void)asura::decodeSHAP(c.payload);
                else if (tag == "HSKN") {
                    auto sk = asura::decodeHSKN(c.version, c.payload);
                    ++hskn[std::format("v{} {}{}", c.version, sk.skin.empty() ? std::string("plain") : std::format("skin x{}B", sk.skinRecordSize),
                                       sk.bodies ? ", bodies" : ", names only")];
                    for (const auto& b : sk.bones)
                        if (b.shape) ++bodyLayouts[b.shape->layout];
                    if (!sk.trailer.empty() && hsknNotes.size() < 12) {
                        std::string n = std::format("{} '{}' ({} bones) ends with bounds:", path.filename().string(), sk.name, sk.bones.size());
                        for (float f : sk.trailer) n += std::format(" {:.4g}", f);
                        hsknNotes.push_back(std::move(n));
                    }
                }
                else if (tag == "HCAN") {
                    auto an = asura::decodeHCAN(c.payload);
                    anims.push_back({an.rotKeys, an.posKeys, an.extraCount, an.data.size()});
                    if (an.staticTracks) ++animsWithStatic;
                    if (!an.hasKeys()) ++animsUndecoded;
                    else {
                        // What follows the keys: extras of 12 bytes, 4 bytes per bone, or something else?
                        const auto extra = std::size_t{an.extraCount} * 12;
                        const auto bones = an.tracks.size();
                        std::string kind;
                        if (an.trailingBytes == extra) kind = "exactly extraCount x 12";
                        else if (an.trailingBytes == extra + 4 * bones) kind = "extraCount x 12 + 4 x bones";
                        else if (an.trailingBytes == 4 * bones) kind = "4 x bones (extras not there)";
                        else if (an.trailingBytes > extra && an.trailingBytes - extra < 4) kind = "extraCount x 12 + 1..3 padding";
                        else kind = std::format("other (trailing {} for {} bones, extra {})", an.trailingBytes, bones, an.extraCount);
                        if (kind.starts_with("other") && animTrailing.size() > 20) kind = "other (more)";
                        ++animTrailing[kind];
                    }
                }
                else if (tag == "SNDN") soundNames += asura::decodeSNDN(c.payload).size();
                else if (tag == "PHON") emitters += asura::decodePHON(c.payload).size();
                else if (tag == "RSCF") {
                    auto res = asura::parseResource(c);
                    if (!res.resource) throw ParseError(res.error);
                    const auto& r = *res.resource;
                    if (r.type == 2) {
                        try { (void)image::decodeAuto(r.data); ++texOk; }
                        catch (const std::exception& ex) {
                            ++texFail;
                            if (texErrors.size() < 10) texErrors.push_back(r.name + ": " + ex.what());
                        }
                    } else if (r.type == 3 || (r.type == 0 && r.unknown == asura::kResourceIdWav)) {
                        (asura::sniffMagic(r.data) == "WAV" ? sndOk : sndFail)++;
                    } else if (r.type == 0 && asura::isMeshId(r.unknown)) {
                        auto& mr = meshResults[r.unknown];
                        try {
                            auto m = asura::decodeMesh(r.unknown, r.data);
                            ++mr.ok;
                            ++mr.trailing[m.trailingBytes];
                            if (m.kind == asura::Mesh::Kind::Multi) ++(m.partIndicesRelative ? mr.relative : mr.absolute);
                        } catch (const std::exception& ex) {
                            ++mr.fail;
                            if (mr.examples.size() < 4)
                                mr.examples.push_back(std::format("{} [{}]: {}\n      {}", r.name, r.data.size(), ex.what(),
                                                                  asura::hexPreview(r.data, 48)));
                        }
                    } else if (r.type == 0 && r.unknown == asura::kResourceIdLevelMesh) {
                        try {
                            auto lm = asura::decodeLevelMesh(r.data);
                            ++envOk;
                            std::size_t padded = 0, relative = 0;
                            for (const auto& o : lm.objects) { padded += o.paddedIndices; relative += o.partIndicesRelative; }
                            envNotes.push_back(std::format("{}: {} objects, max material {}, {} padded, {} relative", path.filename().string(),
                                                           lm.objects.size(), lm.maxMaterial, padded, relative));
                        } catch (const std::exception& ex) {
                            ++envFail;
                            envNotes.push_back(std::format("{}: FAILED {}", path.filename().string(), ex.what()));
                        }
                    } else {
                        ++otherKinds[std::format("type {} id {}", r.type, r.unknown)];
                    }
                } else known = false;
            } catch (const std::exception& ex) {
                err = ex.what();
            }
            if (!known) continue;
            auto& res = results[std::format("{} v{}", tag, c.version)];
            if (err.empty()) { ++res.ok; continue; }
            ++res.fail;
            if (res.examples.size() < 3)
                res.examples.push_back(std::format("{} @0x{:X} [{}]: {}\n      {}", path.filename().string(), c.offset,
                                                   c.payload.size(), err, asura::hexPreview(c.payload, 64)));
        }
    });
    for (const auto& [key, r] : results) {
        print(std::format("{:<10} {:>6} ok {:>6} fail{}\n", key, r.ok, r.fail, r.fail ? "  <-- layout wrong for some" : ""));
        for (const auto& ex : r.examples) print("    " + ex + "\n");
    }
    if (!skyNotes.empty()) {
        print("  Sky boxes (SKYB; faces in stored order, expected dn rt bk lf ft up):\n");
        for (const auto& n : skyNotes) print("    " + n + "\n");
    }
    print(std::format("\ntexture resources decoded: {} ok, {} failed\n", texOk, texFail));
    for (const auto& e : texErrors) print("    " + e + "\n");
    print(std::format("sound resources (type 3, and type 0 id 4) with RIFF/WAVE header: {} ok, {} not\n", sndOk, sndFail));
    for (const auto& [id, mr] : meshResults) {
        print(std::format("mesh resources id {} ({}): {} ok, {} fail; trailing bytes:", id,
                          id == 1 ? "skinned" : id == 5 ? "multi-part" : "rigid", mr.ok, mr.fail));
        for (const auto& [t, n] : mr.trailing) print(std::format(" {}x{}", t, n));
        if (id == asura::kMeshIdMulti) print(std::format("; part indices relative {} / absolute {}", mr.relative, mr.absolute));
        print("\n");
        for (const auto& ex : mr.examples) print("    " + ex + "\n");
    }
    print(std::format("level meshes (type 0 id 0, Env): {} ok, {} failed\n", envOk, envFail));
    print("skeletons decoded:");
    for (const auto& [k, n] : hskn) print(std::format("  [{}] x{}", k, n));
    print("\n  bone collision-body layouts:");
    for (const auto& [k, n] : bodyLayouts) print(std::format("  [{}] x{}", k, n));
    print("\n");
    for (const auto& n : hsknNotes) print("    " + n + "\n");
    print(std::format("level sounds: {} SNDN names, {} PHON emitters\n", soundNames, emitters));
    print(std::format("HCAN: {} with a static (rotCount 0) bone, {} whose key data is too short\n", animsWithStatic, animsUndecoded));
    print("HCAN bytes after the rotation, time and position keys:\n");
    for (const auto& [k, n] : animTrailing) print(std::format("    {} x{}\n", k, n));
    // HCAN key data: find key sizes (rotation, position, extra) that make
    // rot*r + pos*p + extra*e == data bytes (up to 3 bytes of padding) for the most animations.
    if (!anims.empty()) {
        struct Fit { int r, p, e; std::size_t n; };
        std::vector<Fit> fits;
        for (int r = 0; r <= 32; ++r)
            for (int pz = 0; pz <= 32; ++pz)
                for (int e = 0; e <= 64; e += 2) {
                    std::size_t n = 0;
                    for (const auto& a : anims) {
                        const std::size_t need = a.rot * static_cast<std::size_t>(r) + a.pos * static_cast<std::size_t>(pz) +
                                                 a.extra * static_cast<std::size_t>(e);
                        if (a.bytes >= need && a.bytes - need < 4) ++n;
                    }
                    if (n * 10 >= anims.size()) fits.push_back({r, pz, e, n});
                }
        std::sort(fits.begin(), fits.end(), [](const Fit& a, const Fit& b) { return a.n > b.n; });
        print(std::format("animation key sizes (rotation, position, extra bytes) fitting the most of {} HCAN:", anims.size()));
        for (std::size_t i = 0; i < fits.size() && i < 8; ++i) print(std::format("  {}/{}/{} x{}", fits[i].r, fits[i].p, fits[i].e, fits[i].n));
        print("\n");
        int shown = 0;
        print("  sample sizes (rot keys, pos keys, extra, data bytes):");
        for (const auto& a : anims) {
            if (shown++ >= 24) break;
            print(std::format("  ({},{},{},{})", a.rot, a.pos, a.extra, a.bytes));
        }
        print("\n");
    }
    for (const auto& n : envNotes) print("    " + n + "\n");
    print("other resource kinds:");
    for (const auto& [k, n] : otherKinds) print(std::format("  [{}] x{}", k, n));
    print("\n");

    // Compressed containers.
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        auto prefix = fs::readFilePrefix(it->path(), 8).value_or(std::vector<std::byte>{});
        if (asura::detect(prefix) != asura::ContainerKind::Cmp) continue;
        print(std::format("\nAsuraCmp {}:\n", stdfs::relative(it->path(), root, ec).generic_string()));
        auto raw = fs::readFile(it->path());
        if (!raw) continue;
        try {
            for (const auto& p : asura::probeCmp(*raw))
                print(std::format("  variant [{}]: {}{}\n", p.variant.describe(), p.looksRight ? "MATCH " : "",
                                  p.error.empty() ? asura::hexPreview(p.head, 16) : "error: " + p.error));
            asura::CmpVariant used;
            auto data = asura::decompressCmp(*raw, &used);
            auto a = asura::load(data);
            print(std::format("  decompressed {} bytes with [{}]: {} chunks{}\n", data.size(), used.describe(), a.chunks.size(),
                              a.warning.empty() ? "" : ", warning: " + a.warning));
        } catch (const std::exception& e) {
            print(std::format("  FAILED: {}\n", e.what()));
        }
    }
    return 0;
}

// Bigger hex samples of the chunk types that are not decoded yet.
void deepSamples(const stdfs::path& root, const std::vector<std::string>& tagsWanted, std::size_t perTag, std::size_t bytes,
                 std::uint32_t onlyVersion = ~0u) {
    std::map<std::string, std::map<std::uint32_t, int>> taken; // tag -> version -> count
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            if (std::find(tagsWanted.begin(), tagsWanted.end(), tag) == tagsWanted.end()) continue;
            if (onlyVersion != ~0u && c.version != onlyVersion) continue;
            auto& n = taken[tag][c.version];
            if (static_cast<std::size_t>(n) >= perTag) continue;
            ++n;
            print(std::format("--- {} v{} [{} bytes] {} @0x{:X}\n", tag, c.version, c.payload.size(), path.filename().string(), c.offset));
            hexBlock(c.payload, bytes);
        }
    });
}

// HCAN key data hypotheses, scored on every animation that decodes.
// Report 10 showed the bones' position counts are always 1 or equal to the
// rotation count, so keys probably share one time track; sizes fit
// 6 bytes per rotation key (u32 rotation + u16 time?) and 12 per position key.
namespace hcan {

float s10(std::uint32_t x) { return static_cast<float>((x & 512u) ? static_cast<int>(x) - 1024 : static_cast<int>(x)); }

using Quat = std::array<float, 4>;
using Unpack = bool (*)(std::uint32_t, Quat&);

bool xyzSigned(std::uint32_t v, Quat& q) { // x, y, z signed 10-bit / 511, w derived (positive)
    q = {s10(v & 1023u) / 511.0f, s10((v >> 10) & 1023u) / 511.0f, s10((v >> 20) & 1023u) / 511.0f, 0};
    const float s = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
    if (s > 1.0001f) return false;
    q[3] = std::sqrt(std::max(0.0f, 1 - s));
    return true;
}
bool xyzSignedW31(std::uint32_t v, Quat& q) { // as above, bit 31 = sign of w
    if (!xyzSigned(v, q)) return false;
    if (v >> 31) q[3] = -q[3];
    return true;
}
bool smallestThreeTop(std::uint32_t v, Quat& q) { // 3 x signed 10-bit * (1/sqrt2) / 511, bits 30-31 = omitted component
    const float k = 0.70710678f / 511.0f;
    float c[3] = {s10(v & 1023u) * k, s10((v >> 10) & 1023u) * k, s10((v >> 20) & 1023u) * k};
    const float s = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
    if (s > 1.0001f) return false;
    const std::uint32_t idx = v >> 30;
    for (std::uint32_t i = 0, j = 0; i < 4; ++i) q[i] = i == idx ? std::sqrt(std::max(0.0f, 1 - s)) : c[j++];
    return true;
}
bool smallestThreeLow(std::uint32_t v, Quat& q) { // bits 0-1 = omitted component, then 3 x signed 10-bit
    return smallestThreeTop((v >> 2) | ((v & 3u) << 30), q);
}
bool nineBit(std::uint32_t v, Quat& q) { // 3 x offset 9-bit at bit 2 * (1/sqrt2), w derived
    const float k = 0.70710678f;
    q = {static_cast<float>((v >> 2) & 511u) / 511.0f * 2 - 1, static_cast<float>((v >> 11) & 511u) / 511.0f * 2 - 1,
         static_cast<float>((v >> 20) & 511u) / 511.0f * 2 - 1, 0};
    for (int i = 0; i < 3; ++i) q[static_cast<std::size_t>(i)] *= k;
    const float s = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
    if (s > 1.0001f) return false;
    q[3] = std::sqrt(std::max(0.0f, 1 - s));
    return true;
}

struct Packing { const char* name; Unpack fn; };
constexpr Packing kPackings[] = {
    {"xyz s10, w+", xyzSigned}, {"xyz s10, w sign b31", xyzSignedW31}, {"smallest-3 idx b30", smallestThreeTop},
    {"smallest-3 idx b0", smallestThreeLow}, {"9-bit at b2", nineBit},
};

// Where the rotation words and times sit, for key k of R rotation keys.
struct Layout { const char* name; };
constexpr Layout kLayouts[] = {{"[u32 rot x R][u16 time x R]"}, {"[u16 time x R][u32 rot x R]"},
                               {"{u32 rot, u16 time} x R"}, {"{u16 time, u32 rot} x R"}};

bool keyAt(const asura::Animation& a, int layout, std::size_t k, std::uint32_t& word, std::uint16_t& time) {
    const std::size_t R = a.rotKeys;
    std::size_t wo = 0, to = 0;
    switch (layout) {
        case 0: wo = 4 * k; to = 4 * R + 2 * k; break;
        case 1: to = 2 * k; wo = 2 * R + 4 * k; break;
        case 2: wo = 6 * k; to = 6 * k + 4; break;
        default: to = 6 * k; wo = 6 * k + 2; break;
    }
    if (wo + 4 > a.data.size() || to + 2 > a.data.size()) return false;
    std::memcpy(&word, a.data.data() + wo, 4);
    std::memcpy(&time, a.data.data() + to, 2);
    return true;
}

} // namespace hcan

void animationHypotheses(const stdfs::path& root) {
    std::vector<asura::Animation> anims;
    std::map<std::string, int> failures;
    int failDumps = 0;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        for (const auto& c : a.chunks) {
            if (c.tagString() != "HCAN") continue;
            try {
                auto an = asura::decodeHCAN(c.payload);
                if (an.hasKeys()) anims.push_back(std::move(an));
                else ++failures["key data does not fit 6/12/12"];
            } catch (const std::exception& ex) {
                ++failures["bone table"];
                if (failDumps++ < 3) {
                    print(std::format("--- HCAN failing [{} bytes] {}: {}\n", c.payload.size(), path.filename().string(), ex.what()));
                    hexBlock(c.payload, 512);
                }
            }
        }
    });
    print(std::format("{} animations with decoded keys;", anims.size()));
    for (const auto& [k, n] : failures) print(std::format("  {}: {}", k, n));
    print("\n");
    // Times: per bone, do the times start at 0 and rise strictly?
    for (int layout = 0; layout < 4; ++layout) {
        std::size_t bones = 0, rising = 0, startZero = 0;
        std::uint32_t maxTime = 0;
        double ratio = 0;
        std::size_t ratioN = 0;
        for (const auto& a : anims) {
            std::uint32_t animMax = 0;
            for (const auto& t : a.tracks) {
                if (t.rotCount < 2) continue;
                ++bones;
                bool ok = true;
                std::uint16_t prev = 0;
                for (std::uint32_t k = 0; k < t.rotCount; ++k) {
                    std::uint32_t w;
                    std::uint16_t tm;
                    if (!hcan::keyAt(a, layout, t.rotStart + k, w, tm)) { ok = false; break; }
                    if (k == 0 && tm == 0) ++startZero;
                    if (k > 0 && tm <= prev) ok = false;
                    prev = tm;
                    animMax = std::max<std::uint32_t>(animMax, tm);
                }
                if (ok) ++rising;
            }
            maxTime = std::max(maxTime, animMax);
            if (a.duration > 0 && animMax > 0) { ratio += static_cast<double>(animMax) / a.duration; ++ratioN; }
        }
        print(std::format("  times {}: {} of {} multi-key bones rise, {} start at 0, max {}, mean max/duration {:.2f}\n",
                          hcan::kLayouts[layout].name, rising, bones, startZero, maxTime, ratioN ? ratio / static_cast<double>(ratioN) : 0.0));
    }
    // Rotations: mean 1 - |dot| between neighbouring keys of a bone (small = smooth).
    for (int layout = 0; layout < 4; ++layout) {
        std::string line = std::format("  rotations {}:", hcan::kLayouts[layout].name);
        for (const auto& pk : hcan::kPackings) {
            double sum = 0;
            std::size_t pairs = 0, invalid = 0;
            for (const auto& a : anims)
                for (const auto& t : a.tracks) {
                    hcan::Quat prev{};
                    bool have = false;
                    for (std::uint32_t k = 0; k < t.rotCount; ++k) {
                        std::uint32_t w;
                        std::uint16_t tm;
                        hcan::Quat q;
                        if (!hcan::keyAt(a, layout, t.rotStart + k, w, tm)) break;
                        if (!pk.fn(w, q)) { ++invalid; have = false; continue; }
                        if (have) {
                            const float d = prev[0] * q[0] + prev[1] * q[1] + prev[2] * q[2] + prev[3] * q[3];
                            sum += 1 - std::fabs(d);
                            ++pairs;
                        }
                        prev = q;
                        have = true;
                    }
                }
            line += std::format("  [{}] {:.4f} ({} invalid)", pk.name, pairs ? sum / static_cast<double>(pairs) : 0.0, invalid);
        }
        print(line + "\n");
    }
    // Positions after the rotation keys (6*R bytes in): are they plausible floats?
    std::size_t finite = 0, total = 0;
    float maxAbs = 0;
    for (const auto& a : anims)
        for (std::size_t k = 0; k < a.posKeys * 3; ++k) {
            float f;
            const std::size_t o = 6 * static_cast<std::size_t>(a.rotKeys) + 4 * k;
            if (o + 4 > a.data.size()) break;
            std::memcpy(&f, a.data.data() + o, 4);
            ++total;
            if (std::isfinite(f) && std::fabs(f) < 1000) { ++finite; maxAbs = std::max(maxAbs, std::fabs(f)); }
        }
    print(std::format("  positions as f32 x3 after the rotation keys: {} of {} plausible, max |value| {:.4g}\n", finite, total, maxAbs));
}

// Audio: every Bink file decoded in full (a packet that runs out of bits
// mid-block counts as failed), the speech lists and which file their offsets
// point into, the sound mappings, and the per-level esfx / MRVB values.
// A 32-bit word as an int when it looks like one (small, or all ones), else as a float.
std::string mixedWord(std::uint32_t w) {
    if (w < 0x00100000u || w >= 0xFFFF0000u) return std::format("#{}", static_cast<std::int32_t>(w));
    float f;
    std::memcpy(&f, &w, 4);
    return std::format("{:.4g}", f);
}

struct WavInfo {
    bool ok = false;
    std::uint16_t format = 0, channels = 0, bits = 0, blockAlign = 0;
    std::uint32_t rate = 0, dataBytes = 0, riffSize = 0;
    std::string chunks; // chunk ids in order
};

WavInfo wavInfo(std::span<const std::byte> d) {
    WavInfo w;
    auto u32 = [&](std::size_t o) { std::uint32_t v = 0; if (o + 4 <= d.size()) std::memcpy(&v, d.data() + o, 4); return v; };
    auto u16 = [&](std::size_t o) { std::uint16_t v = 0; if (o + 2 <= d.size()) std::memcpy(&v, d.data() + o, 2); return v; };
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WAVE", 4) != 0) return w;
    w.riffSize = u32(4);
    for (std::size_t o = 12; o + 8 <= d.size();) {
        const std::string id(reinterpret_cast<const char*>(d.data() + o), 4);
        const auto size = u32(o + 4);
        w.chunks += (w.chunks.empty() ? "" : ",") + id;
        if (id == "fmt ") {
            w.format = u16(o + 8);
            w.channels = u16(o + 10);
            w.rate = u32(o + 12);
            w.blockAlign = u16(o + 20);
            w.bits = u16(o + 22);
        } else if (id == "data") {
            w.dataBytes = size;
            w.ok = w.rate != 0;
        }
        o += 8 + size + (size & 1);
    }
    return w;
}

// Every ambient emitter of SP_00, SP_01 and SP_Menu as the original reads
// the record (0x439B00): flags bit 0 repeat, 1 panned, 2 box, 3 occlusion,
// 4 starts on; and the ambient switches (ENTI 14) that name each.
void ambienceReport(const stdfs::path& root) {
    asura::ResourceIndex index;
    index.build(root);
    std::set<stdfs::path> levels;
    for (const auto& c : index.chunks())
        if (c.chunkTag == "PHON") levels.insert(c.container);
    for (const char* want : {"sp_00", "sp_01", "sp_menu"}) {
        for (const auto& level : levels) {
            if (fs::toLower(level.stem().string()) != want) continue;
            std::vector<asura::SoundName> names;
            std::vector<asura::SoundEmitter> emitters;
            for (const auto* c : index.chunksIn(level, "SNDN"))
                if (auto d = asura::ResourceIndex::readData(*c)) try { for (auto& n : asura::decodeSNDN(*d)) names.push_back(n); } catch (const std::exception&) {}
            for (const auto* c : index.chunksIn(level, "PHON"))
                if (auto d = asura::ResourceIndex::readData(*c)) try { for (auto& e : asura::decodePHON(*d)) emitters.push_back(e); } catch (const std::exception&) {}
            std::map<std::uint32_t, std::string> switches;
            for (const auto* c : index.chunksIn(level, "ENTI"))
                if (auto d = asura::ResourceIndex::readData(*c)) try {
                    if (auto L = asura::decodeLogic(*d); L && L->type == asura::logic::kAmbientSwitch)
                        switches[L->ambientId] += std::format(" switch {} ({})", L->id, L->enabled ? "on" : "off");
                } catch (const std::exception&) {}
            print(std::format("{}: {} emitters\n", level.filename().string(), emitters.size()));
            for (const auto& e : emitters) {
                std::string name = "?";
                for (const auto& n : names)
                    if (n.id == e.soundId) name = n.path;
                const bool repeat = e.flags & 1;
                const char* how = !(e.flags & 0x10) ? "starts off" : !repeat ? "plays once" : e.intervalMax == 0 ? "loops" : "repeats";
                print(std::format("  {} sound {} {}: at {:.2f} {:.2f} {:.2f}, distance {:g}..{:g}, flags 0x{:02X} ({}), interval {:g}..{:g}, delay {:g}, "
                                  "volume {:g}..{:g}, pitch {:g}..{:g}, box {:g} {:g} {:g} / {:g} {:g} {:g}{}\n",
                                  e.uniqueId, e.soundId, name, e.position[0], e.position[1], e.position[2], e.minDistance, e.maxDistance, e.flags, how,
                                  e.intervalMin, e.intervalMax, e.startDelay, e.volume[0], e.volume[1], e.pitch[0], e.pitch[1], e.boxInner[0],
                                  e.boxInner[1], e.boxInner[2], e.boxOuter[0], e.boxOuter[1], e.boxOuter[2],
                                  switches.contains(e.uniqueId) ? ";" + switches[e.uniqueId] : std::string()));
            }
        }
    }
}

void beamReport(const stdfs::path& root) {
    // Cutscene events of type 9 (beams, 0x41D6B0) per level, as decoded,
    // and whether the beam texture resolves.
    asura::ResourceIndex index;
    index.build(root);
    const auto* tex = index.find("specialfx\\beams.bmp");
    print(std::format("specialfx\\beams.bmp: {}\n", tex ? std::format("{} in {}", tex->name, tex->container.filename().string()) : std::string("not found")));
    // The average colour of each quarter (the pool's texture modes 0..3), to
    // tell which one the menu's blue-white column uses.
    auto quarters = [&](const asura::ResourceEntry* e, const char* what) {
        if (!e) return;
        auto data = asura::ResourceIndex::readData(*e);
        if (!data) return;
        try {
            const auto img = image::decodeAuto(*data);
            const int w = static_cast<int>(img.width), h = static_cast<int>(img.height);
            static const char* kName[4] = {"top left (mode 0 / other)", "top right (mode 1)", "bottom left (mode 2)", "bottom right (mode 3)"};
            print(std::format("{} {}x{}:\n", what, w, h));
            for (int q = 0; q < 4; ++q) {
                const int x0 = (q & 1) ? w / 2 : 0, y0 = (q & 2) ? h / 2 : 0;
                double sum[4] = {0, 0, 0, 0}, weighted[3] = {0, 0, 0};
                for (int y = y0; y < y0 + h / 2; ++y)
                    for (int x = x0; x < x0 + w / 2; ++x) {
                        const auto* px = &img.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4];
                        for (int c = 0; c < 4; ++c) sum[c] += px[c];
                        for (int c = 0; c < 3; ++c) weighted[c] += px[c] * px[3] / 255.0;
                    }
                const double n = std::max(1.0, static_cast<double>(w / 2) * (h / 2));
                print(std::format("  {}: average r {:.0f} g {:.0f} b {:.0f} a {:.0f}; times alpha r {:.0f} g {:.0f} b {:.0f}\n", kName[q], sum[0] / n, sum[1] / n,
                                  sum[2] / n, sum[3] / n, weighted[0] / n, weighted[1] / n, weighted[2] / n));
            }
        } catch (const std::exception& ex) {
            print(std::format("{}: {}\n", what, ex.what()));
        }
    };
    quarters(tex, "beams.bmp");
    std::set<stdfs::path> levels;
    for (const auto& c : index.chunks())
        if (c.chunkTag == "CUTS") levels.insert(c.container);
    for (const auto& level : levels) {
        std::vector<std::vector<std::byte>> keep;
        std::vector<asura::CutsceneChunk> chunks;
        const auto entries = index.chunksIn(level, {"CUTS", "CTAC", "CTTR", "CTAT", "CTEV"});
        keep.reserve(entries.size());
        for (const auto* c : entries)
            if (auto d = asura::ResourceIndex::readData(*c)) {
                keep.push_back(std::move(*d));
                chunks.push_back({c->chunkTag, c->chunkVersion, c->chunkFlags, keep.back()});
            }
        std::size_t errors = 0;
        for (const auto& sc : asura::decodeCutscenes(chunks, &errors))
            for (const auto& e : sc.events) {
                if (e.type != 9) continue;
                std::string params;
                for (float v : e.beam) params += std::format(" {:g}", v);
                print(std::format("{} '{}' at {:g} s: from {:.2f} {:.2f} {:.2f} to {:.2f} {:.2f} {:.2f}, mode {}, params{}\n", level.filename().string(), sc.name,
                                  e.time, e.beamFrom[0], e.beamFrom[1], e.beamFrom[2], e.beamTo[0], e.beamTo[1], e.beamTo[2], e.beamMode, params));
            }
    }
}

// Speech files' RIFF chunks: does a line carry mouth or lip data next to
// its samples (a cue, list or unknown chunk) for the original to move
// mouths with? Lists the chunk tags and sizes of a few scripted lines.
void speechChunkReport(const stdfs::path& root) {
    asura::ResourceIndex index;
    index.build(root);
    std::size_t shown = 0;
    std::map<std::string, std::size_t> tagCount;
    std::size_t files = 0;
    for (const auto& e : index.entries()) {
        if (!e.isSound()) continue;
        const auto name = fs::toLower(e.name);
        if (name.find("spch_en") == std::string::npos) continue;
        auto d = asura::ResourceIndex::readData(e);
        if (!d || d->size() < 12) continue;
        const auto* b = reinterpret_cast<const unsigned char*>(d->data());
        if (std::memcmp(b, "RIFF", 4) != 0) {
            if (shown < 6) { print(std::format("{}: not RIFF, starts {:02X} {:02X} {:02X} {:02X}, {} bytes\n", e.name, b[0], b[1], b[2], b[3], d->size())); ++shown; }
            continue;
        }
        ++files;
        std::string line = std::format("{} ({} bytes):", e.name, d->size());
        std::size_t at = 12;
        while (at + 8 <= d->size()) {
            const std::string tag(reinterpret_cast<const char*>(b + at), 4);
            const std::uint32_t size = b[at + 4] | (b[at + 5] << 8) | (b[at + 6] << 16) | (std::uint32_t{b[at + 7]} << 24);
            line += std::format(" {}({})", tag, size);
            ++tagCount[tag];
            at += 8 + size + (size & 1);
        }
        if (at < d->size()) line += std::format(" +{} bytes after the chunks", d->size() - at);
        if (shown < 12) { print(line + "\n"); ++shown; }
    }
    std::string all = std::format("{} speech files; chunk tags:", files);
    for (const auto& [t, n] : tagCount) all += std::format(" {} x{}", t, n);
    print(all + "\n");
}

// The model pixel shader (ps.1.1 in the executable's data) adds a second
// texture (stage 1) times the base texture's alpha times constant c0 to the
// lit colour: a gloss term masked by texture alpha. This lists the
// characters' textures' alpha (a mask would vary) and any texture whose
// name suggests a gloss, specular or environment map, to find stage 1.
void glossReport(const stdfs::path& root) {
    asura::ResourceIndex index;
    index.build(root);
    std::size_t shown = 0;
    for (const auto& e : index.entries()) {
        if (!e.isTexture()) continue;
        const auto name = fs::toLower(e.name);
        const auto file = fs::toLower(e.container.string());
        const bool character = file.find("pcchars") != std::string::npos || file.find("hudcore") != std::string::npos;
        bool hint = false;
        for (const char* w : {"spec", "env", "gloss", "shin", "chrome", "reflect", "light", "highlight", "fresnel", "ramp", "sphere"})
            hint = hint || name.find(w) != std::string::npos;
        if (!character && !hint) continue;
        if (shown >= 120) break;
        auto d = asura::ResourceIndex::readData(e);
        if (!d) continue;
        std::string line = std::format("{} ({}){}", e.name, e.container.filename().string(), hint ? " [name hint]" : "");
        try {
            const auto img = image::decodeAuto(*d);
            std::uint64_t sum = 0;
            std::size_t below = 0, n = img.rgba.size() / 4;
            std::uint8_t lo = 255, hi = 0;
            for (std::size_t i = 0; i < n; ++i) {
                const auto a = img.rgba[i * 4 + 3];
                sum += a;
                lo = std::min(lo, a);
                hi = std::max(hi, a);
                if (a < 250) ++below;
            }
            line += std::format(": {}x{} {}, alpha {}..{} mean {:.0f}, {:.0f}% below 250", img.width, img.height, img.sourceFormat, lo, hi,
                                n ? static_cast<double>(sum) / static_cast<double>(n) : 0.0, n ? 100.0 * static_cast<double>(below) / static_cast<double>(n) : 0.0);
        } catch (const std::exception& ex) {
            line += std::string(": ") + ex.what();
        }
        print(line + "\n");
        ++shown;
    }
}

void speechReport(const stdfs::path& root) {
    // Script speech as the engine plays it: each level's tannoys (ENTI
    // 0x8016: speech 22000 + line, "tannoy" string line) and the lines its
    // script has characters say (0x8008/0x8009: speech 24000 + line,
    // "scripted" string line), and its HUD text (0x8011 to player 1). The
    // speech resource's name should match the text and the level.
    asura::ResourceIndex index;
    index.build(root);
    asura::SoundBank bank;
    bank.build(index);
    std::map<std::uint32_t, asura::StringTable> tables;
    asura::StringTable main;
    for (const auto& e : index.chunks()) {
        if (e.chunkTag != "PTXT" && e.chunkTag != "LTXT") continue;
        auto d = asura::ResourceIndex::readData(e);
        if (!d) continue;
        asura::Chunk c;
        std::copy_n(e.chunkTag.data(), 4, c.tag.begin());
        c.version = e.chunkVersion;
        c.payload = *d;
        try {
            if (e.chunkTag == "LTXT") {
                if (fs::toLower(e.container.filename().string()) == "english.asr") main = asura::decodeLTXT(c);
                continue;
            }
            auto t = asura::decodePTXT(c);
            if (t.language == 0 && !tables.contains(t.key)) {
                print(std::format("PTXT '{}' key 0x{:08X}: {} strings ({})\n", t.name, t.key, t.strings.strings.size(), e.container.filename().string()));
                tables[t.key] = std::move(t.strings);
            }
        } catch (const std::exception& ex) {
            print(std::format("{} in {}: {}\n", e.chunkTag, e.container.filename().string(), ex.what()));
        }
    }
    const auto tannoyKey = asura::textHash("tannoy"), scriptedKey = asura::textHash("scripted");
    auto text = [&](std::uint32_t table, std::uint32_t line) {
        if (table == 0) return main.get(line);
        auto it = tables.find(table);
        return it == tables.end() ? std::string("(no table)") : it->second.get(line);
    };
    auto speech = [&](std::uint32_t id) {
        const auto* e = bank.speech(id);
        return e ? e->name : std::string("(no speech)");
    };
    std::set<stdfs::path> levels;
    for (const auto& c : index.chunks())
        if (c.chunkTag == "ENTI" && fs::toLower(c.container.filename().string()).find("save") == std::string::npos) levels.insert(c.container);
    std::size_t tannoys = 0, tannoySpeech = 0, lines = 0, lineSpeech = 0;
    for (const auto& level : levels) {
        const auto lname = level.filename().string();
        for (const auto* c : index.chunksIn(level, "ENTI")) {
            auto d = asura::ResourceIndex::readData(*c);
            if (!d || d->size() < 4) continue;
            const auto t = asura::decodeTannoy(*d);
            if (!t) continue;
            std::uint32_t id = 0;
            std::memcpy(&id, d->data(), 4);
            ++tannoys;
            tannoySpeech += bank.speech(asura::kTannoySpeechBase + t->line) ? 1 : 0;
            print(std::format("{} tannoy {} v{} line {}: a {} {:g}/{:g}, b {} {:g}/{:g}, c {}, playing {} | {} | \"{}\"\n", lname, id, t->version, t->line,
                              t->aOn, t->a0, t->a1, t->bOn, t->b0, t->b1, t->c, t->playing, speech(asura::kTannoySpeechBase + t->line),
                              text(tannoyKey, t->line)));
        }
        for (const auto* c : index.chunksIn(level, "SMSG")) {
            auto d = asura::ResourceIndex::readData(*c);
            if (!d) continue;
            asura::Chunk ch;
            ch.tag = {'S', 'M', 'S', 'G'};
            ch.version = c->chunkVersion;
            ch.payload = *d;
            asura::StoredMessages sm;
            try { sm = asura::decodeSMSG(ch); } catch (const std::exception&) { continue; }
            for (std::size_t li = 0; li < sm.lists.size(); ++li)
                for (const auto& m : sm.lists[li]) {
                    std::uint32_t w[4]{};
                    std::memcpy(w, m.payload.data(), std::min<std::size_t>(m.payload.size(), 16));
                    if ((m.id == 0x8008 || m.id == 0x8009) && m.payload.size() >= 4) {
                        ++lines;
                        lineSpeech += bank.speech(asura::kScriptedSpeechBase + w[0]) ? 1 : 0;
                        print(std::format("{} list {}: 0x{:X} to {} line {} | {} | \"{}\"\n", lname, li, m.id, m.target, w[0],
                                          speech(asura::kScriptedSpeechBase + w[0]), text(scriptedKey, w[0])));
                    }
                    if (m.id == 0x8011 && m.payload.size() >= 12)
                        print(std::format("{} list {}: 0x8011 to {} words {} {} 0x{:X} | as string, type, table: \"{}\"\n", lname, li, m.target, w[0], w[1],
                                          w[2], text(w[2], w[0])));
                }
        }
    }
    print(std::format("tannoys {} ({} with speech), script lines {} ({} with speech)\n", tannoys, tannoySpeech, lines, lineSpeech));
    // SP_00's scripted lines (the loader preloads 24161..24189 for it): who
    // says what, to match against the NPCs' starting orders below.
    for (std::uint32_t line = 155; line <= 195; ++line)
        print(std::format("scripted line {}: {} | \"{}\"\n", line, speech(asura::kScriptedSpeechBase + line), text(scriptedKey, line)));
    // The characters' AI blocks (formats/asura/CharacterAi, docs/SCRIPTING.md
    // 6a) in SP_00 and SP_01: the header, the counts, the orders read so far
    // and every word after them up to the placement, plus where the bytes
    // {5, 3, 0 or 1, 1000} (a say order to player 1, by its writer's layout)
    // turn up in that rest.
    for (const auto& level : levels) {
        const auto lname = fs::toLower(level.filename().string());
        if (lname != "sp_00.pc" && lname != "sp_01.pc") continue;
        for (const auto* c : index.chunksIn(level, "ENTI")) {
            auto d = asura::ResourceIndex::readData(*c);
            if (!d || d->size() < 8) continue;
            std::uint32_t id = 0, type = 0;
            std::memcpy(&id, d->data(), 4);
            std::memcpy(&type, d->data() + 4, 4);
            if ((type & 0xFFFF) != 0x8001) continue;
            const auto e = asura::decodeENTI(*d);
            auto wordAt = [&](std::size_t at) {
                std::uint32_t v = 0;
                if (at + 4 <= d->size()) std::memcpy(&v, d->data() + at, 4);
                return v;
            };
            auto words = [&](std::size_t from, std::size_t to) {
                std::string out;
                for (std::size_t at = from, k = 0; at + 4 <= to; at += 4, ++k) {
                    const auto v = wordAt(at);
                    const float f = std::bit_cast<float>(v);
                    out += std::format("{}{}", k % 12 ? " " : std::format("\n      +{:4}:", at),
                                       (v > 0x10000 && v != 0xFFFFFFFFu && std::isfinite(f) && std::fabs(f) > 1e-4f && std::fabs(f) < 1e6f) ? std::format("{:g}f", f)
                                                                                                                                     : std::to_string(v));
                }
                return out;
            };
            const auto ai = asura::decodeCharacterAi(*d);
            print(std::format("{} character {} '{}' [{} bytes]{}\n", level.filename().string(), id, e.name, d->size(),
                              ai ? std::format(": AI v{} at byte {}, hasLinks {}, words {}, points {}, orders {}, links {}, tail words {}", ai->version, ai->offset,
                                               ai->hasLinks, ai->block[11], ai->block[16], ai->orderCount, ai->block[60], ai->block[61])
                                 : std::string(": no AI block found")));
            print(std::format("    before the AI block:{}\n", words(0, ai ? ai->offset : std::min<std::size_t>(d->size(), 160))));
            if (const auto tail = asura::decodeCharacterTail(*d)) {
                std::string sheet;
                for (const auto& [crime, count] : tail->charges) sheet += std::format(" crime {} x{}", crime, count);
                print(std::format("    tail: lists {} {} {} {} (death {}, arrest {}), class {}, character {}, health {:g}, sheet:{}\n", tail->lists[0],
                                  tail->lists[1], tail->lists[2], tail->lists[3], tail->onDeath(), tail->onArrest(), tail->npcClass, tail->character,
                                  tail->health, sheet.empty() ? std::string(" none") : sheet));
            } else {
                print("    tail: does not fit the layout\n");
            }
            if (!ai) continue;
            print(std::format("    block:{}\n", words(ai->offset + 8, ai->offset + 8 + 62 * 4)));
            for (std::size_t i = 0; i < ai->points.size(); ++i)
                print(std::format("    point {}: {:.2f} {:.2f} {:.2f}\n", i, ai->points[i][0], ai->points[i][1], ai->points[i][2]));
            for (const auto& o : ai->orders)
                print(std::format("    order type {} at +{}: {}\n", o.type, o.offset,
                                  o.type == asura::kSayOrder ? std::format("say line {} to {} a {:g} b {:g} c {:g} flags {} | {} | \"{}\"", o.line, o.target, o.a, o.b,
                                                                           o.c, o.flags, speech(asura::kScriptedSpeechBase + o.line), text(scriptedKey, o.line))
                                                             : std::format("version {}, {} words", o.version, o.words.size())));
            if (!ai->ordersComplete) print(std::format("    stopped at order type {} (layout not known)\n", ai->stoppedAt));
            const std::size_t end = d->size() >= 76 ? d->size() - 76 : d->size();
            print(std::format("    rest up to the placement:{}\n", words(ai->rawOffset, end)));
            for (std::size_t at = ai->rawOffset; at + 32 <= end; at += 4)
                if (wordAt(at) == asura::kSayOrder && wordAt(at + 4) == 3 && wordAt(at + 8) <= 1 && wordAt(at + 12) == 1000)
                    print(std::format("    say pattern at +{}: line {} | \"{}\"\n", at, wordAt(at + 28), text(scriptedKey, wordAt(at + 28))));
        }
    }
    // Objectives as the engine reads them (asura::decodeObjectives), and
    // the marker points (ENTI 0x800B).
    std::size_t objsChunks = 0, objsFailed = 0, markers = 0;
    for (const auto& c : index.chunks()) {
        if (c.chunkTag == "ENTI") {
            auto d = asura::ResourceIndex::readData(c);
            if (!d) continue;
            if (const auto m = asura::decodeMarker(*d)) {
                std::uint32_t id = 0;
                std::memcpy(&id, d->data(), 4);
                ++markers;
                print(std::format("{} marker {} v{}: at {:.2f} {:.2f} {:.2f} offset {:g} {:g} {:g} attach {} colour 0x{:06X} flags {}\n",
                                  c.container.filename().string(), id, m->version, m->position[0], m->position[1], m->position[2], m->offset[0],
                                  m->offset[1], m->offset[2], m->attach, m->colour, m->flags));
            }
        }
        if (c.chunkTag != "objs") continue;
        ++objsChunks;
        auto d = asura::ResourceIndex::readData(c);
        if (!d) continue;
        try {
            const auto list = asura::decodeObjectives(c.chunkVersion, *d);
            print(std::format("{} objs v{}: owner {}, {} objectives\n", c.container.filename().string(), c.chunkVersion, list.owner, list.nodes.size()));
            for (const auto& n : list.nodes) {
                std::string slots, own, entries;
                for (const auto& sl : n.slots) slots += std::format(" {{{},{},{},{}}}", sl.when, sl.target, sl.action, sl.arg);
                for (const auto v : n.own) own += std::format(" {}", v);
                for (const auto& e : n.entries) entries += std::format(" ({},{})", e.entity, e.status);
                print(std::format("  {} kind {} order {} state {}{}{}{} title {} \"{}\" desc {} reward {} marker {}/{} own[{}] entries[{}]{} slots[{}] d4 {} d8 {}\n",
                                  n.id, n.kind, n.order, n.state, n.active ? " active" : "", n.fatal ? " fatal" : "", n.latch ? " latch" : "", n.title,
                                  main.get(n.title), n.description, n.reward, n.markerId, n.markerState, own, entries,
                                  n.counter ? std::format(" counter {}/{} +{}", n.progress, n.target, n.perUnitReward) : std::string(), slots, n.d4, n.d8));
            }
        } catch (const std::exception& ex) {
            ++objsFailed;
            print(std::format("{} objs v{}: {}\n", c.container.filename().string(), c.chunkVersion, ex.what()));
        }
    }
    print(std::format("objs chunks {} ({} failed), marker points {}\n", objsChunks, objsFailed, markers));
}

void particleReport(const stdfs::path& root) {
    // ENTI type 0xA emitters per level, as asura::decodeParticleEmitter
    // reads them: levels, blend modes and template flags in use, named
    // templates (PCLT chunks), and the first few records in full.
    asura::ResourceIndex index;
    index.build(root);
    const auto* tex = index.find("specialfx\\partclfx.tga");
    print(std::format("specialfx\\partclfx.tga: {}\n", tex ? std::format("{} in {}", tex->name, tex->container.filename().string()) : std::string("not found")));
    std::size_t pclt = 0;
    for (const auto& c : index.chunks())
        if (c.chunkTag == "PCLT") ++pclt;
    print(std::format("PCLT chunks (named templates): {}\n", pclt));
    std::map<std::uint32_t, std::size_t> blends, flags;
    std::map<std::string, std::size_t> names;
    std::size_t total = 0, endless = 0, on = 0, attached = 0, wind = 0, chance = 0, full = 0;
    std::set<stdfs::path> levels;
    for (const auto& c : index.chunks())
        if (c.chunkTag == "ENTI" && fs::toLower(c.container.filename().string()).find("save") == std::string::npos) levels.insert(c.container);
    for (const auto& level : levels) {
        std::size_t here = 0;
        for (const auto* c : index.chunksIn(level, "ENTI")) {
            auto d = asura::ResourceIndex::readData(*c);
            if (!d) continue;
            const auto r = asura::decodeParticleEmitter(*d);
            if (!r) continue;
            ++here;
            ++total;
            ++blends[r->templ.blend];
            ++flags[r->templ.flags];
            endless += r->endless ? 1 : 0;
            on += r->startsOn ? 1 : 0;
            attached += r->attachTo != 999 ? 1 : 0;
            wind += r->wind ? 1 : 0;
            chance += r->byChance ? 1 : 0;
            if (r->named) ++names[r->templateName];
            if (full < 24 || fs::toLower(level.filename().string()).find("menu") != std::string::npos) {
                ++full;
                const auto& t = r->templ;
                print(std::format("{} v{}: at {:.2f} {:.2f} {:.2f} dir {:.2f} {:.2f} {:.2f} speed {:g} rate {:g} for {:g}{}{} spread {:g}; uv {:g} {:g} {:g} {:g}, "
                                  "life rate {:g}, size {:g}..{:g}, blend {}, colour {:.2f} {:.2f} {:.2f} {:.2f} -> {:.2f} {:.2f} {:.2f} {:.2f}, flags 0x{:X}; "
                                  "wind {} ({:.2f} {:.2f} {:.2f} speed {:g}..{:g}{}{}), follows {}, chance {} {:g}, gravity {:g}, start age {:g}{}\n",
                                  level.filename().string(), r->version, r->position[0], r->position[1], r->position[2], r->direction[0], r->direction[1],
                                  r->direction[2], r->speed, r->rate, r->lifetime, r->endless ? " endless" : "", r->startsOn ? " on" : " off", r->spread,
                                  t.uv[0], t.uv[1], t.uv[2], t.uv[3], t.lifeRate, t.startSize, t.endSize, t.blend, t.startColour[0], t.startColour[1],
                                  t.startColour[2], t.startColour[3], t.endColour[0], t.endColour[1], t.endColour[2], t.endColour[3], t.flags,
                                  r->wind ? "on" : "off", r->windDirection[0], r->windDirection[1], r->windDirection[2], r->windSpeed, r->windSpeedMax,
                                  r->gusts ? " gusts" : "", r->turbulence ? " turbulent" : "", r->attachTo, r->byChance ? "on" : "off", r->chance,
                                  r->gravity, r->startAge, r->named ? " named '" + r->templateName + "'" : ""));
            }
        }
        if (here) print(std::format("  {}: {} emitters\n", level.filename().string(), here));
    }
    print(std::format("total {}: {} endless, {} start on, {} follow an object, {} with wind, {} by chance\n", total, endless, on, attached, wind, chance));
    for (const auto& [b, n] : blends) print(std::format("  blend mode {}: {}\n", b, n));
    for (const auto& [f, n] : flags) print(std::format("  template flags 0x{:X}: {}\n", f, n));
    for (const auto& [nm, n] : names) print(std::format("  named template '{}': {}\n", nm, n));
}

void visibilityReport(const stdfs::path& root) {
    // MLIN against the Env objects: the counts must agree for the lists to be
    // used; the first objects' boxes and lists show how they line up.
    asura::ResourceIndex index;
    index.build(root);
    std::set<stdfs::path> levels;
    for (const auto& c : index.chunks())
        if (c.chunkTag == "MLIN") levels.insert(c.container);
    for (const auto& level : levels) {
        std::vector<std::vector<std::uint32_t>> lists;
        std::string err;
        for (const auto* c : index.chunksIn(level, "MLIN"))
            if (auto d = asura::ResourceIndex::readData(*c)) try { lists = asura::decodeMLIN(c->chunkVersion, *d); } catch (const std::exception& e) { err = e.what(); }
        std::optional<asura::LevelMesh> mesh;
        for (const auto* c : index.chunksIn(level, "Env"))
            if (auto d = asura::ResourceIndex::readData(*c)) try { mesh = asura::decodeLevelMesh(*d); } catch (const std::exception&) {}
        std::size_t entries = 0, self = 0, maxList = 0;
        for (std::size_t i = 0; i < lists.size(); ++i) {
            entries += lists[i].size();
            maxList = std::max(maxList, lists[i].size());
            if (std::find(lists[i].begin(), lists[i].end(), i) != lists[i].end()) ++self;
        }
        print(std::format("{}: MLIN {} lists, {} entries (longest {}, {} list themselves){}; Env {} objects, {} groups\n", level.filename().string(),
                          lists.size(), entries, maxList, self, err.empty() ? "" : " error " + err, mesh ? mesh->objects.size() : 0,
                          mesh ? mesh->groups.size() : 0));
        if (!mesh || fs::toLower(level.stem().string()) != "sp_00") continue;
        for (std::size_t i = 0; i < mesh->objects.size() && i < 24; ++i) {
            std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            for (const auto& v : mesh->objects[i].vertices)
                for (std::size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], v.pos[k]); hi[k] = std::max(hi[k], v.pos[k]); }
            std::string l;
            if (i < lists.size())
                for (std::size_t k = 0; k < lists[i].size() && k < 16; ++k) l += std::format(" {}", lists[i][k]);
            print(std::format("  object {}: {} verts, box {:.1f} {:.1f} {:.1f} .. {:.1f} {:.1f} {:.1f}, list{}\n", i, mesh->objects[i].vertices.size(),
                              lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], l));
        }
    }
}

void audioReport(const stdfs::path& root) {
    std::error_code ec;
    // --- Bink: every packet of every file parsed (no transform); one line per failure.
    std::vector<stdfs::path> biks;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        if (fs::toLower(it->path().extension().string()) == ".bik") biks.push_back(it->path());
    }
    std::sort(biks.begin(), biks.end());
    std::size_t okFiles = 0, totalPackets = 0, totalFailed = 0;
    std::map<std::string, int> kinds;
    for (const auto& path : biks) {
        const auto rel = stdfs::relative(path, root, ec).generic_string();
        try {
            auto raw = fs::readFile(path);
            if (!raw) { print(std::format("  {}: unreadable\n", rel)); continue; }
            const auto f = bink::parse(*raw);
            bool allOk = true;
            for (std::size_t t = 0; t < f.tracks.size(); ++t) {
                const auto& tr = f.tracks[t];
                const auto packets = bink::audioPackets(f, *raw, t);
                bink::AudioDecoder parser(tr.sampleRate, tr.channels(), tr.usesDct());
                parser.transform = false;
                std::vector<float> none;
                std::size_t failed = 0;
                for (const auto& p : packets) failed += parser.decodePacket(p, none) ? 0 : 1;
                ++kinds[std::format("{}x{} video, audio {} Hz {}ch {}", f.width, f.height, tr.sampleRate, tr.channels(), tr.usesDct() ? "DCT" : "RDFT")];
                if (failed) print(std::format("  {}: track {}: {} of {} packets failed\n", rel, t, failed, packets.size()));
                totalPackets += packets.size();
                totalFailed += failed;
                allOk &= failed == 0;
            }
            okFiles += allOk;
        } catch (const std::exception& ex) {
            print(std::format("  {}: FAIL {}\n", rel, ex.what()));
        }
    }
    print(std::format("Bink: {} files, {} decode every packet; {} audio packets, {} failed\n", biks.size(), okFiles, totalPackets, totalFailed));
    for (const auto& [k, n] : kinds) print(std::format("  {} x{}\n", k, n));
    std::fflush(g_out);

    // --- Every sound resource's WAV format, and the speech list resolved through SoundBank.
    asura::ResourceIndex index;
    index.build(root);
    std::map<std::string, int> formats;
    std::size_t bad = 0, sizeMismatch = 0;
    for (const auto& e : index.entries()) {
        if (!e.isSound()) continue;
        auto data = asura::ResourceIndex::readData(e);
        const auto w = data ? wavInfo(*data) : WavInfo{};
        if (!w.ok) { ++bad; continue; }
        if (w.riffSize + 8 != e.dataSize) ++sizeMismatch;
        ++formats[std::format("{} fmt 0x{:X} {} Hz {}ch {} bit align {} [{}]", e.type == 3 ? "sound " : "speech", w.format, w.rate, w.channels,
                              w.bits, w.blockAlign, w.chunks)];
    }
    print(std::format("\nWAV resources: {} without RIFF/fmt/data, {} where RIFF size + 8 != resource size\n", bad, sizeMismatch));
    for (const auto& [k, n] : formats) print(std::format("  {} x{}\n", k, n));

    asura::SoundBank bank;
    bank.build(index);
    std::size_t riffOk = 0, riffBad = 0;
    std::map<std::string, int> speechFormats;
    std::vector<std::uint32_t> ids;
    for (const auto& [id, e] : bank.speechEntries()) {
        ids.push_back(id);
        auto data = asura::ResourceIndex::readData(e);
        const auto w = data ? wavInfo(*data) : WavInfo{};
        if (!w.ok) { ++riffBad; continue; }
        ++riffOk;
        ++speechFormats[std::format("fmt 0x{:X} {} Hz {}ch {} bit", w.format, w.rate, w.channels, w.bits)];
    }
    std::sort(ids.begin(), ids.end());
    print(std::format("\nspeech ids: {} (resolved to WAV data: {}, not: {}; with an indexed resource name at that offset: {})\n", bank.speechCount(),
                      riffOk, riffBad, bank.speechNamed()));
    for (const auto& [k, n] : speechFormats) print(std::format("  {} x{}\n", k, n));
    for (std::size_t i = 0; i < ids.size(); i += std::max<std::size_t>(1, ids.size() / 40))
        print(std::format("    {} -> {}\n", ids[i], bank.speech(ids[i])->name));

    // --- Sound mappings per level, each id resolved against the level's SNDN and the speech ids.
    print(std::format("\nsound mappings resolved against type 3 sound ids ({} distinct; the level's own first):\n", bank.soundIdCount()));
    for (const auto& m : index.chunks()) {
        if (m.chunkTag != "SMAP") continue;
        auto data = asura::ResourceIndex::readData(m);
        if (!data) continue;
        std::map<std::uint32_t, std::string> names;
        for (const auto* c : index.chunksIn(m.container, "SNDN"))
            if (auto d = asura::ResourceIndex::readData(*c))
                try { for (auto& n : asura::decodeSNDN(*d)) names[n.id] = n.path; } catch (const std::exception&) {}
        bank.setLevel(m.container, {}, {});
        auto describe = [&](std::uint32_t id) {
            if (const auto* s = bank.sound(id))
                return std::format("{} {}{}", id, s->name, s->container == m.container ? "" : " (from " + s->container.filename().string() + ")");
            if (auto it = names.find(id); it != names.end()) return std::format("{} sndn:{}", id, it->second);
            return std::format("{} ?", id);
        };
        try {
            for (const auto& x : asura::decodeSoundMappings(*data))
                print(std::format("  {}: {}  ->  {}\n", m.container.filename().string(), describe(x.from), describe(x.to)));
        } catch (const std::exception& ex) {
            print(std::format("  {}: {}\n", m.container.filename().string(), ex.what()));
        }
    }

    // --- Ambient emitters (PHON) per level: does each id name an SNDN entry, the level's own type 3 sound, or neither?
    print("\nambient emitters per level: emitters, SNDN names, ids found in SNDN / as the level's own type 3 sound / neither:\n");
    {
        std::set<stdfs::path> levels;
        for (const auto& c : index.chunks()) if (c.chunkTag == "PHON") levels.insert(c.container);
        for (const auto& level : levels) {
            std::vector<asura::SoundName> names;
            std::vector<asura::SoundEmitter> emitters;
            for (const auto* c : index.chunksIn(level, "SNDN"))
                if (auto d = asura::ResourceIndex::readData(*c)) try { for (auto& n : asura::decodeSNDN(*d)) names.push_back(n); } catch (const std::exception&) {}
            for (const auto* c : index.chunksIn(level, "PHON"))
                if (auto d = asura::ResourceIndex::readData(*c)) try { for (auto& e : asura::decodePHON(*d)) emitters.push_back(e); } catch (const std::exception&) {}
            std::set<std::uint32_t> sndn;
            for (const auto& n : names) sndn.insert(n.id);
            bank.setLevel(level, {}, {});
            std::size_t inSndn = 0, inOwn = 0, neither = 0, both = 0;
            std::set<std::uint32_t> missing;
            for (const auto& e : emitters) {
                const bool a = sndn.contains(e.soundId), b = bank.sound(e.soundId) && bank.sound(e.soundId)->container == level;
                inSndn += a; inOwn += b; both += a && b;
                if (!a && !b) { ++neither; missing.insert(e.soundId); }
            }
            std::string l = std::format("  {}: {} emitters, {} names; {} / {} / {} (both {})", level.filename().string(), emitters.size(), names.size(), inSndn, inOwn,
                                        neither, both);
            if (!missing.empty()) {
                l += "; missing ids:";
                int k = 0;
                for (auto id : missing) {
                    if (k++ == 8) { l += " ..."; break; }
                    const auto* any = bank.sound(id);
                    l += any ? std::format(" {} (elsewhere: {} in {})", id, any->name, any->container.filename().string()) : std::format(" {}", id);
                }
                l += "; level's own sound ids:";
                int shownIds = 0;
                for (const auto& c : index.chunks())
                    if (c.chunkTag == "SND3" && c.container == level && shownIds++ < 12) l += std::format(" {}", c.id);
                if (shownIds == 0) l += " none";
            }
            if (!emitters.empty() && names.empty() && inOwn) {
                const auto* s0 = bank.sound(emitters.front().soundId);
                if (s0) l += std::format("; e.g. {} -> {}", emitters.front().soundId, s0->name);
            }
            print(l + "\n");
        }
    }

    // --- esfx (environment effect), MRVB, every RSCF id (for the mapping ids), and music names.
    // Music and video names in the loose files (the executable), in file order.
    std::vector<std::string> musicStrings;
    auto scanStrings = [&](std::span<const std::byte> bytes, const std::string& where) {
        const auto* p = reinterpret_cast<const char*>(bytes.data());
        const std::size_t n = bytes.size();
        for (std::size_t i = 0; i < n;) {
            std::size_t j = i;
            while (j < n && std::isprint(static_cast<unsigned char>(p[j]))) ++j;
            if (j - i >= 4 && j - i <= 160) {
                const std::string s(p + i, j - i);
                const auto low = fs::toLower(s);
                for (const char* key : {".bik", "music", "action\\", "tension\\", "cutscene", "fmv"})
                    if (low.find(key) != std::string::npos) {
                        if (musicStrings.size() < 200) musicStrings.push_back(std::format("{} @0x{:X}: \"{}\"", where, i, s));
                        break;
                    }
            }
            i = j + 1;
        }
    };
    std::map<std::string, std::pair<int, std::string>> shortForms;
    std::map<std::uint32_t, std::uint32_t> type3Count;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto where = path.filename().string();
        std::optional<asura::Emod> emod;
        for (const auto& c : a.chunks)
            if (c.tagString() == "EMOD") try { emod = asura::decodeEMOD(c.payload); } catch (const std::exception&) {}
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            try {
                if (tag == "RSCF") {
                    auto res = asura::parseResource(c);
                    if (!res.resource) continue;
                    const auto& r = *res.resource;
                    if (r.type == 3) ++type3Count[r.unknown];
                } else if (tag == "esfx") {
                    const auto fx = asura::decodeEnvEffect(c.version, c.payload);
                    if (fx.points.empty() && fx.objectRanges.empty()) {
                        auto& e = shortForms[std::format("esfx v{}: type {} size {:.3g} colour {:.3g} {:.3g} {:.3g} param {:.3g}", c.version, fx.type, fx.size,
                                                         fx.colour[0], fx.colour[1], fx.colour[2], fx.param)];
                        if (e.first++ == 0) e.second = where;
                        continue;
                    }
                    std::array<float, 4> lo{1e30f, 1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f, -1e30f};
                    for (const auto& p : fx.points)
                        for (int k = 0; k < 4; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
                    print(std::format("\nesfx v{} in {}: type {} size {:.3g} colour {:.3g} {:.3g} {:.3g} param {:.3g}; {} points, {} object ranges (EMOD objects: {})\n",
                                      c.version, where, fx.type, fx.size, fx.colour[0], fx.colour[1], fx.colour[2], fx.param, fx.points.size(),
                                      fx.objectRanges.size(), emod ? std::to_string(emod->objects.size()) : std::string("no EMOD")));
                    print(std::format("  x {:.2f}..{:.2f}  y {:.2f}..{:.2f}  z {:.2f}..{:.2f}  w {:.4g}..{:.4g}\n", lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], lo[3], hi[3]));
                    // Ranges [first, end): valid? Which object boxes hold each range's points?
                    std::vector<std::array<float, 6>> boxes, localBoxes;
                    if (emod)
                        for (const auto& o : emod->objects) {
                            std::array<float, 6> box{1e30f, -1e30f, 1e30f, -1e30f, 1e30f, -1e30f}, local = box;
                            for (const auto& v : o.mesh.vertices)
                                for (int k = 0; k < 3; ++k) {
                                    box[2 * k] = std::min(box[2 * k], v[k] + o.pivot[k]);
                                    box[2 * k + 1] = std::max(box[2 * k + 1], v[k] + o.pivot[k]);
                                    local[2 * k] = std::min(local[2 * k], v[k]);
                                    local[2 * k + 1] = std::max(local[2 * k + 1], v[k]);
                                }
                            boxes.push_back(box);
                            localBoxes.push_back(local);
                        }
                    auto inside = [](const std::array<float, 6>& box, const std::array<float, 4>& p, float slack) {
                        for (int k = 0; k < 3; ++k)
                            if (p[k] < box[2 * k] - slack || p[k] > box[2 * k + 1] + slack) return false;
                        return true;
                    };
                    std::size_t valid = 0, empty = 0, covered = 0, inOwn = 0, inOwnLocal = 0, inAny = 0, falls = 0;
                    for (std::size_t i = 0; i < fx.objectRanges.size(); ++i) {
                        const auto [first, end] = fx.objectRanges[i];
                        if (i && first < fx.objectRanges[i - 1][0]) ++falls;
                        if (first > end || end > fx.points.size()) continue;
                        ++valid;
                        if (first == end) ++empty;
                        covered += end - first;
                        for (auto j = first; j < end; ++j) {
                            if (i < boxes.size() && inside(boxes[i], fx.points[j], 0.5f)) ++inOwn;
                            if (i < boxes.size() && inside(localBoxes[i], fx.points[j], 0.5f)) ++inOwnLocal;
                        }
                    }
                    std::size_t floorOf = 0; // points with an object box whose floor (min y) is within 0.1 below/above the point
                    for (const auto& p : fx.points) {
                        bool any = false, floor = false;
                        for (const auto& b : boxes)
                            if (inside(b, p, 0.05f)) { any = true; if (std::fabs(b[2] - p[1]) < 0.1f || std::fabs(b[3] - p[1]) < 0.1f) floor = true; }
                        inAny += any;
                        floorOf += floor;
                    }
                    print(std::format("  ranges: {} valid ({} empty), first falls {} times, points covered {} of {}\n", valid, empty, falls, covered, fx.points.size()));
                    print(std::format("  points in their range's object box: {} (world) / {} (object-local); inside any object box: {}; at a box's top or bottom: {}\n",
                                      inOwn, inOwnLocal, inAny, floorOf));
                    // The table as stored: start[N] then end[N] (report 22). Score the decoded reading
                    // against the others tried, by the share of points inside the object they are given to.
                    std::vector<std::uint32_t> flat;
                    for (const auto& r : fx.objectRanges) flat.push_back(r[0]);
                    for (const auto& r : fx.objectRanges) flat.push_back(r[1]);
                    auto score = [&](auto&& rangeOf, std::size_t objects) {
                        std::size_t given = 0, in = 0;
                        for (std::size_t k = 0; k < objects && k < boxes.size(); ++k) {
                            const auto [first, end] = rangeOf(k);
                            if (first >= end || end > fx.points.size()) continue;
                            for (auto j = first; j < end; ++j) { ++given; in += inside(boxes[k], fx.points[j], 0.05f); }
                        }
                        return std::format("{} of {} points inside", in, given);
                    };
                    const std::size_t n = fx.objectRanges.size();
                    print("  readings (object k gets points ...):\n");
                    print("    start[k], end[k] (decoded):           " + score([&](std::size_t k) { return std::pair<std::uint32_t, std::uint32_t>{flat[k], flat[n + k]}; }, n) + "\n");
                    print("    flat offsets, [w[k], w[k+1]), k < N:   " + score([&](std::size_t k) { return std::pair<std::uint32_t, std::uint32_t>{flat[k], flat[k + 1]}; }, n) + "\n");
                    print("    flat offsets, [w[N+k], w[N+k+1]):      " + score([&](std::size_t k) {
                              return k + 1 < n ? std::pair<std::uint32_t, std::uint32_t>{flat[n + k], flat[n + k + 1]} : std::pair<std::uint32_t, std::uint32_t>{0, 0}; }, n) + "\n");
                    // Where the flat list falls, with its neighbours.
                    for (std::size_t k = 1; k < flat.size(); ++k)
                        if (flat[k] < flat[k - 1]) {
                            std::string l = std::format("    falls at word {} (N = {}):", k, n);
                            for (std::size_t j = k >= 4 ? k - 4 : 0; j < flat.size() && j < k + 5; ++j) l += std::format(" {}", flat[j]);
                            print(l + "\n");
                        }
                    std::string tail = "    last 12 words:";
                    for (std::size_t j = flat.size() >= 12 ? flat.size() - 12 : 0; j < flat.size(); ++j) tail += std::format(" {}", flat[j]);
                    print(tail + "\n");
                } else if (tag == "MRVB") {
                    const auto w = asura::decodeMRVB(c.payload);
                    if (w.size() <= 2) {
                        std::string k = std::format("MRVB v{}:", c.version);
                        for (auto x : w) k += " " + mixedWord(x);
                        auto& e = shortForms[k];
                        if (e.first++ == 0) e.second = where;
                        continue;
                    }
                    std::map<std::int32_t, int> hist;
                    for (std::size_t i = 2; i < w.size(); ++i) ++hist[static_cast<std::int32_t>(w[i])];
                    std::string h;
                    for (const auto& [v, n] : hist) h += std::format(" {}:{}", v, n);
                    print(std::format("\nMRVB v{} in {}: count {} second {} (EMOD objects: {}), value counts{}\n", c.version, where, w[0], w[1],
                                      emod ? std::to_string(emod->objects.size()) : std::string("no EMOD"), h));
                    if (emod && emod->objects.size() + 2 == w.size()) {
                        std::map<std::int32_t, std::vector<std::string>> byValue;
                        for (std::size_t i = 0; i < emod->objects.size(); ++i) {
                            const auto v = static_cast<std::int32_t>(w[i + 2]);
                            if (v >= 0) byValue[v].push_back(std::format("{}:{}", i, emod->objects[i].name));
                        }
                        for (const auto& [v, objs] : byValue) {
                            std::string l = std::format("  value {}:", v);
                            for (std::size_t k = 0; k < objs.size() && k < 16; ++k) l += " " + objs[k];
                            if (objs.size() > 16) l += std::format(" +{} more", objs.size() - 16);
                            print(l + "\n");
                        }
                    }
                }
            } catch (const std::exception& ex) {
                print(std::format("  {} {}: {}\n", where, tag, ex.what()));
            }
        }
    });
    print("\nesfx / MRVB short forms:\n");
    for (const auto& [k, v] : shortForms) print(std::format("  {}  x{} (e.g. {})\n", k, v.first, v.second));

    if (!type3Count.empty())
        print(std::format("\ntype 3 (sound) resource ids: {} distinct, {}..{}\n", type3Count.size(), type3Count.begin()->first, type3Count.rbegin()->first));

    // Loose files that are not Asura containers or Bink (the executable, ini files, ...).
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec) || it->file_size(ec) > (64u << 20)) continue;
        if (fs::toLower(it->path().extension().string()) == ".bik") continue;
        auto prefix = fs::readFilePrefix(it->path(), 8).value_or(std::vector<std::byte>{});
        if (asura::detect(prefix) != asura::ContainerKind::Unknown) continue;
        if (auto raw = fs::readFile(it->path())) scanStrings(*raw, stdfs::relative(it->path(), root, ec).generic_string());
    }
    print(std::format("\nmusic and video strings in loose files, in file order ({}):\n", musicStrings.size()));
    for (const auto& m : musicStrings) print("  " + m + "\n");
}

// HCAN: whole small animations with several keys, and the start of the key data of larger ones.
void animationSamples(const stdfs::path& root) {
    int small = 0, large = 0;
    std::set<std::pair<std::uint32_t, std::uint32_t>> seen;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        for (const auto& c : a.chunks) {
            if (c.tagString() != "HCAN") continue;
            asura::Animation an;
            try { an = asura::decodeHCAN(c.payload); } catch (const std::exception&) { continue; }
            if (an.rotKeys < 2) continue;                                  // skip single-pose animations
            if (!seen.insert({an.rotKeys, an.posKeys}).second) continue;  // one per key-count signature
            const bool isSmall = an.data.size() <= 640;
            if (isSmall ? small >= 8 : large >= 2) continue;
            (isSmall ? small : large)++;
            print(std::format("--- HCAN '{}' [{} bytes] {}: {} bones, {:.4g}s, a {:.4g}, turn {:.4g}, keys {}/{}, extra {}, data at 0x{:X} ({} bytes)\n",
                              an.name, c.payload.size(), path.filename().string(), an.tracks.size(), an.duration, an.blend, an.turn,
                              an.rotKeys, an.posKeys, an.extraCount, an.dataOffset, an.data.size()));
            std::string counts = "    per bone rot/pos:";
            for (std::size_t i = 0; i < an.tracks.size() && i < 40; ++i)
                counts += std::format(" {}/{}", an.tracks[i].rotCount, an.tracks[i].posCount);
            print(counts + "\n");
            hexBlock(std::span<const std::byte>(an.data), isSmall ? an.data.size() : 4096);
        }
    });
}

// Every animation clip by name, per file, so the clip each character plays
// (idle, walk, death...) can be matched with the ATBL tables.
void animationNameReport(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        std::string line;
        std::size_t n = 0;
        for (const auto& c : a.chunks) {
            if (c.tagString() != "HCAN") continue;
            asura::Animation an;
            try { an = asura::decodeHCAN(c.payload); } catch (const std::exception&) { continue; }
            line += std::format(" {}({},{:.3g}s)", an.name, an.tracks.size(), an.duration);
            ++n;
        }
        if (n) print(std::format("--- {}: {} clips\n   {}\n", path.filename().string(), n, line));
    });
}

// Character animation as the game view does it (game/ActorClips): per
// skinned model in each character file, its skeleton, the clips the tables
// give it and whether they move it. "moves" is the largest distance any
// vertex travels between the clip's start and half way through; 0 means
// the clip leaves the model in one pose.
void actorAnimationReport(const stdfs::path& root) {
    struct Model {
        std::string file, name;
        std::vector<asura::MeshVertex> verts;
        std::vector<asura::Skeleton> skeletons;
        std::string textures;
    };
    std::vector<Model> models;
    std::vector<std::vector<std::byte>> clipData;
    game::ClipLibrary lib;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto ext = fs::toLower(path.extension().string());
        const auto stem = fs::toLower(path.stem().string());
        std::vector<asura::Skeleton> skeletons;
        std::vector<std::pair<std::string, std::vector<asura::MeshVertex>>> meshes;
        std::string fileTextures; // TEXT names and texture resources in the file, in order
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            if (ext == ".asr" && tag == "TEXT") {
                try {
                    const auto names = asura::decodeTEXT(c).names;
                    fileTextures += std::format(" TEXT[{}]", names.size());
                    for (std::size_t k = 0; k < names.size() && k < 6; ++k) fileTextures += " " + names[k];
                } catch (const std::exception&) {}
            }
            if (ext == ".asr" && tag == "RSCF") {
                auto res = asura::parseResource(c);
                if (res.resource && res.resource->type == 2 && fileTextures.size() < 600) fileTextures += " tex:" + res.resource->name;
            }
            if (tag == "HCAN") {
                try {
                    const auto an = asura::decodeHCAN(c.payload);
                    lib.names.push_back(fs::toLower(an.name));
                    clipData.emplace_back(c.payload.begin(), c.payload.end());
                } catch (const std::exception&) {}
            } else if (tag == "ATBL") {
                try { lib.tables.push_back({stem, asura::decodeATBL(c)}); } catch (const std::exception&) {}
            } else if (ext == ".asr" && tag == "HSKN") {
                try { skeletons.push_back(asura::decodeHSKN(c.version, c.payload)); } catch (const std::exception&) {}
            } else if (ext == ".asr" && tag == "RSCF") {
                auto res = asura::parseResource(c);
                if (!res.resource || res.resource->type != 0 || res.resource->unknown != asura::kMeshIdSkinned) continue;
                try { meshes.emplace_back(res.resource->name, asura::decodeMesh(res.resource->unknown, res.resource->data).vertices); } catch (const std::exception&) {}
            }
        }
        for (auto& [name, verts] : meshes) models.push_back({path.filename().string(), name, std::move(verts), skeletons, fileTextures});
    });
    lib.load = [&](std::size_t i) -> std::optional<asura::Animation> {
        try { return asura::decodeHCAN(clipData.at(i)); } catch (const std::exception&) { return std::nullopt; }
    };
    print(std::format("{} clips, {} tables, {} skinned models in .asr files\n", lib.names.size(), lib.tables.size(), models.size()));
    std::size_t animated = 0;
    for (const auto& m : models) {
        const auto maxBone = game::maxBoneUsed(m.verts);
        auto stem = fs::toLower(stdfs::path(m.file).stem().string());
        auto modelLower = fs::toLower(stdfs::path(m.name).stem().string());
        // decodeMesh divides the stored values by 3 (shader register offsets);
        // count any that were not a whole multiple of 3.
        std::size_t notWhole = 0;
        for (const auto& v : m.verts)
            for (std::size_t j = 0; j < 4; ++j)
                if (v.weights[j] > 0 && std::fabs(v.bones[j] - std::round(v.bones[j])) > 1e-3f) ++notWhole;
        std::string line = std::format("--- {} \"{}\": {} vertices, bones used up to {} (stored x 3; {} not a multiple of 3); skeletons:", m.file, m.name,
                                       m.verts.size(), maxBone, notWhole);
        for (const auto& sk : m.skeletons) line += std::format(" '{}'({})", sk.name, sk.bones.size());
        if (!m.textures.empty()) line += "\n    textures in the file:" + m.textures;
        const int k = game::pickSkeleton(m.skeletons, maxBone, modelLower);
        if (k < 0) {
            print(line + "\n    no skeleton with enough bones: drawn rigid\n");
            continue;
        }
        const auto& sk = m.skeletons[static_cast<std::size_t>(k)];
        const auto clips = game::findActorClips(lib, stem, sk.bones.size());
        line += std::format("\n    skeleton '{}', clips from {}", sk.name, clips.source.empty() ? "nothing" : clips.source);
        // Bone names (is there a jaw or mouth bone speech could move?).
        line += "\n    bones:";
        for (std::size_t b = 0; b < sk.bones.size(); ++b) line += std::format(" {}:{}", b, sk.bones[b].name.empty() ? "-" : sk.bones[b].name);
        const auto bind = game::bindPose(sk);
        std::vector<game::Vec3> base, rest, moved;
        game::skin(m.verts, bind, bind, rest);
        float restErr = 0;
        for (std::size_t i = 0; i < rest.size(); ++i)
            for (std::size_t j = 0; j < 3; ++j) restErr = std::max(restErr, std::abs(rest[i][j] - m.verts[i].pos[j]));
        line += std::format("; bind pose skins back within {:.3g}", restErr);
        auto describe = [&](const char* what, int idx) {
            if (idx < 0) { line += std::format("\n      {}: none", what); return; }
            const auto& c = clips.clips[static_cast<std::size_t>(idx)];
            game::skin(m.verts, bind, game::animationPose(sk, c, 0, true), base);
            game::skin(m.verts, bind, game::animationPose(sk, c, c.duration * 0.5f, true), moved);
            float far = 0, fromBind = 0;
            for (std::size_t i = 0; i < base.size(); ++i) {
                float d = 0, e = 0;
                for (std::size_t j = 0; j < 3; ++j) {
                    d += (base[i][j] - moved[i][j]) * (base[i][j] - moved[i][j]);
                    e += (base[i][j] - rest[i][j]) * (base[i][j] - rest[i][j]);
                }
                far = std::max(far, std::sqrt(d));
                fromBind = std::max(fromBind, std::sqrt(e));
            }
            line += std::format("\n      {}: {} ({:.3g}s) moves {:.3g}, start is {:.3g} from bind", what, c.name, c.duration, far, fromBind);
        };
        describe("stand", clips.unarmed.stand);
        describe("walk", clips.unarmed.walk);
        describe("death", clips.unarmed.death);
        describe("surrender", clips.unarmed.surrender);
        describe("arrested", clips.unarmed.arrested);
        describe("surrender start", clips.unarmed.surrenderStart);
        describe("arrest start", clips.unarmed.arrestStart);
        describe("arrest loop", clips.unarmed.arrestLoop);
        describe("talk", clips.unarmed.talk);
        describe("armed stand", clips.armed.stand);
        describe("armed walk", clips.armed.walk);
        for (std::size_t i = 0; i < clips.misses.size() && i < 6; ++i) line += "\n      missed " + clips.misses[i];
        if (clips.misses.size() > 6) line += std::format("\n      ... {} more missed", clips.misses.size() - 6);
        animated += clips.unarmed.stand >= 0 ? 1 : 0;
        print(line + "\n");
    }
    print(std::format("{} of {} models have a standing clip\n", animated, models.size()));
}

// The movies (FMVs/*.bik): header, and how far our video decoder gets on
// the first frames with the tables this build has.
void movieReport(const stdfs::path& root) {
    const auto dir = fs::resolveCaseInsensitive(root, "FMVs");
    if (!dir) { print("no FMVs folder\n"); return; }
    std::error_code ec;
    std::vector<stdfs::path> files;
    for (const auto& e : stdfs::directory_iterator(*dir, ec))
        if (fs::toLower(e.path().extension().string()) == ".bik") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        auto data = fs::readFile(f);
        if (!data) continue;
        try {
            const auto b = bink::parse(*data);
            std::string line = std::format("{}: BIK{} {} x {}, {} frames at {}/{} fps, flags 0x{:X}, {} audio track(s)", f.filename().string(), b.version,
                                           b.width, b.height, b.frameCount, b.fpsNumerator, b.fpsDenominator, b.videoFlags, b.tracks.size());
            for (const auto& t : b.tracks) line += std::format(" [{} Hz, flags 0x{:X}]", t.sampleRate, t.flags);
            bink::VideoDecoder d(b, bink::videoTables());
            std::size_t ok = 0;
            for (std::size_t i = 0; i < b.frameCount && i < 3; ++i) {
                if (!d.decode(bink::videoPacket(b, *data, i))) { line += "\n    " + d.error(); break; }
                ++ok;
            }
            print(std::format("{}\n    first frames decoded: {}\n", line, ok));
        } catch (const std::exception& e) {
            print(std::format("{}: {}\n", f.filename().string(), e.what()));
        }
    }
}

// Decodes a Bink file's video to raw planar YUV 4:2:0 (Y, then Cb, then Cr
// per frame, cropped to the picture), for comparing with other decoders.
int cmdBinkYuv(const std::string& in, const std::string& out) {
    auto data = fs::readFile(in);
    if (!data) { print(std::format("cannot read {}\n", in)); return 1; }
    const auto file = bink::parse(*data);
    bink::VideoDecoder d(file, bink::videoTables());
    std::ofstream o(out, std::ios::binary);
    std::size_t frames = 0;
    for (std::size_t i = 0; i < file.frameCount; ++i) {
        if (!d.decode(bink::videoPacket(file, *data, i))) {
            print(std::format("{}\n", d.error()));
            break;
        }
        for (int p = 0; p < 3; ++p) {
            const auto w = p ? (file.width + 1) / 2 : file.width, h = p ? (file.height + 1) / 2 : file.height;
            for (std::uint32_t y = 0; y < h; ++y)
                o.write(reinterpret_cast<const char*>(d.plane(p) + static_cast<std::ptrdiff_t>(y) * d.stride(p)), static_cast<std::streamsize>(w));
        }
        ++frames;
    }
    print(std::format("{} of {} frames, {} x {}; blocks:", frames, file.frameCount, file.width, file.height));
    for (auto n : d.blockCounts) print(std::format(" {}", n));
    print("\n");
    return frames == file.frameCount ? 0 : 1;
}

void resourceSamples(const stdfs::path& root) {
    asura::ResourceIndex index;
    index.build(root);
    std::map<std::uint32_t, std::uint64_t> counts, bytes;
    std::map<std::uint32_t, std::map<std::string, std::uint64_t>> exts;
    for (const auto& e : index.entries()) {
        ++counts[e.type];
        bytes[e.type] += e.dataSize;
        auto dot = e.name.find_last_of('.');
        ++exts[e.type][dot == std::string::npos ? "(none)" : fs::toLower(e.name.substr(dot))];
    }
    print(std::format("{} unique resources, {} duplicates, {} index errors\n", index.entries().size(), index.duplicates(), index.errors().size()));
    for (const auto& err : index.errors()) print("  " + err + "\n");
    for (const auto& [t, n] : counts) {
        print(std::format("type {}: {} resources, {} bytes; extensions:", t, n, bytes[t]));
        for (const auto& [x, k] : exts[t]) print(std::format(" {}x{}", x, k));
        print("\n");
    }
    // Data samples for resource kinds we cannot decode yet.
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> shown;
    for (const auto& e : index.entries()) {
        if (e.isTexture() || e.isSound() || e.isMesh() || e.type == 6) continue;
        auto& n = shown[{e.type, e.id}];
        if (n++ >= 4) continue;
        auto data = asura::ResourceIndex::readData(e);
        print(std::format("--- type {} id {} [{} bytes] {}\n", e.type, e.id, e.dataSize, e.name));
        if (data) hexBlock(*data, 512);
    }
    // One rigid mesh in full, to explain the trailing bytes.
    for (const auto& e : index.entries()) {
        if (!(e.type == 0 && e.id == asura::kMeshIdRigid) || e.dataSize > 2048) continue;
        auto data = asura::ResourceIndex::readData(e);
        print(std::format("--- rigid mesh, whole [{} bytes] {}\n", e.dataSize, e.name));
        if (data) hexBlock(*data, 2048);
        break;
    }
}

// Field statistics over every EMOD (level structure) and SHAP, to pin down
// the fields that are still unknown.
void levelStats(const stdfs::path& root) {
    asura::ResourceIndex index;
    index.build(root);
    std::map<std::string, std::map<std::uint64_t, std::uint64_t>> hist; // field -> value -> count
    auto note = [&](const std::string& field, std::uint64_t v) {
        auto& h = hist[field];
        if (h.size() < 24 || h.contains(v)) ++h[v];
        else ++h[~0ull]; // "other"
    };
    std::size_t levels = 0, objects = 0, polys = 0, failed = 0;
    for (const auto& c : index.chunks()) {
        if (c.chunkTag != "EMOD") continue;
        auto data = asura::ResourceIndex::readData(c);
        if (!data) continue;
        try {
            const auto e = asura::decodeEMOD(*data);
            ++levels;
            std::size_t lv = 0, lp = 0;
            for (const auto& o : e.objects) {
                ++objects;
                lv += o.mesh.vertices.size();
                lp += o.mesh.polygons.size();
                for (std::size_t i = 0; i < 3; ++i) note(std::format("object field {}", i), o.fields[i]);
                note("body unknown", o.mesh.unknown);
                for (const auto& b : o.mesh.bounds) { note("bounds u16 a", b.a); note("bounds u16 b", b.b); }
                note("extra u16 arrays", o.mesh.extraArrays);
                note("body fields 4,5 (x16 + y)", o.mesh.field4 * 16 + o.mesh.field5);
                for (auto m : o.mesh.materials) note("polygon material", m);
                for (auto m : o.mesh.extra) note("polygon extra", m);
                std::size_t tris = 0;
                for (const auto& p : o.mesh.polygons) tris += p[3] == 0xFFFF;
                note("triangles per object (vs quads)", tris);
            }
            polys += lp;
            print(std::format("  {} v{} '{}': {} objects, {} vertices, {} polygons\n", c.name, c.chunkVersion, e.levelName, e.objects.size(), lv, lp));
        } catch (const std::exception& ex) {
            ++failed;
            print(std::format("  {} v{}: FAILED {}\n", c.name, c.chunkVersion, ex.what()));
        }
    }
    print(std::format("EMOD: {} levels decoded, {} failed, {} objects, {} polygons\n", levels, failed, objects, polys));

    // Env (textured mesh) against EMOD and the container's TEXT lists, to
    // work out object order, coordinate space and the material -> texture map.
    auto bbox = [](auto begin, auto end, auto pos) {
        std::array<float, 6> b{1e30f, -1e30f, 1e30f, -1e30f, 1e30f, -1e30f};
        for (auto it = begin; it != end; ++it) {
            const auto& p = pos(*it);
            for (std::size_t k = 0; k < 3; ++k) { b[2 * k] = std::min(b[2 * k], p[k]); b[2 * k + 1] = std::max(b[2 * k + 1], p[k]); }
        }
        return std::format("x {:.1f}..{:.1f} y {:.1f}..{:.1f} z {:.1f}..{:.1f}", b[0], b[1], b[2], b[3], b[4], b[5]);
    };
    int detailed = 0;
    for (const auto& env : index.chunks()) {
        if (env.chunkTag != "Env") continue;
        auto data = asura::ResourceIndex::readData(env);
        if (!data) continue;
        asura::LevelMesh lm;
        try { lm = asura::decodeLevelMesh(*data); }
        catch (const std::exception& ex) { print(std::format("  {}: Env FAILED {}\n", env.container.filename().string(), ex.what())); continue; }
        std::size_t verts = 0, tris = 0;
        std::map<std::uint32_t, std::size_t> trisPerMaterial;
        for (const auto& o : lm.objects) {
            verts += o.vertices.size();
            for (const auto& t : o.triangles()) { ++tris; ++trisPerMaterial[t.material]; }
        }
        print(std::format("  {} Env: {} objects, {} vertices, {} triangles, materials 0..{}\n", env.container.filename().string(),
                          lm.objects.size(), verts, tris, lm.maxMaterial));
        auto texts = index.chunksIn(env.container, "TEXT");
        std::string textCounts;
        for (std::size_t i = 0; i < texts.size(); ++i) {
            auto td = asura::ResourceIndex::readData(*texts[i]);
            if (!td) continue;
            asura::Chunk c;
            c.tag = {'T', 'E', 'X', 'T'};
            c.version = texts[i]->chunkVersion;
            c.payload = *td;
            try {
                const auto names = asura::decodeTEXT(c).names;
                textCounts += std::format(" #{}:{}", i, names.size());
                if (detailed < 2 && i < 3) {
                    print(std::format("    TEXT #{} v{} ({} names):", i, c.version, names.size()));
                    for (std::size_t k = 0; k < std::min<std::size_t>(names.size(), 48); ++k) print(std::format(" [{}]{}", k, names[k]));
                    print("\n");
                }
            } catch (const std::exception&) { textCounts += std::format(" #{}:bad", i); }
        }
        print(std::format("    TEXT chunks in this container ({}):{}\n", texts.size(), textCounts));
        if (detailed < 2) {
            print("    triangles per material:");
            for (const auto& [m, n] : trisPerMaterial) print(std::format(" {}:{}", m, n));
            print("\n");
            for (const auto& emodEntry : index.chunksIn(env.container, "EMOD")) {
                auto ed = asura::ResourceIndex::readData(*emodEntry);
                if (!ed) continue;
                try {
                    const auto em = asura::decodeEMOD(*ed);
                    for (std::size_t i = 0; i < std::min<std::size_t>(6, std::min(em.objects.size(), lm.objects.size())); ++i) {
                        const auto& eo = em.objects[i];
                        const auto& lo = lm.objects[i];
                        print(std::format("    object {}: EMOD '{}' pivot ({:.1f}, {:.1f}, {:.1f}) {} | Env {}\n", i, eo.name, eo.pivot[0],
                                          eo.pivot[1], eo.pivot[2],
                                          bbox(eo.mesh.vertices.begin(), eo.mesh.vertices.end(), [](const auto& v) -> const auto& { return v; }),
                                          bbox(lo.vertices.begin(), lo.vertices.end(), [](const auto& v) -> const auto& { return v.pos; })));
                    }
                } catch (const std::exception& ex) { print(std::format("    EMOD: {}\n", ex.what())); }
            }
            const auto& v0 = lm.objects.empty() || lm.objects[0].vertices.empty() ? asura::LevelVertex{} : lm.objects[0].vertices[0];
            print(std::format("    first vertex: pos ({}, {}, {}) normal ({}, {}, {}) colour {:08X} uv ({}, {})\n", v0.pos[0], v0.pos[1],
                              v0.pos[2], v0.normal[0], v0.normal[1], v0.normal[2], v0.colour, v0.uv[0], v0.uv[1]));
            ++detailed;
        }
    }
    for (const auto& [field, h] : hist) {
        print(std::format("  {}:", field));
        for (const auto& [v, n] : h) print(v == ~0ull ? std::format(" other x{}", n) : std::format(" {}x{}", v, n));
        print("\n");
    }
}

// Whole or large dumps of resources whose layout is being worked out.
void resourceDumps(const stdfs::path& root) {
    asura::ResourceIndex index;
    index.build(root);
    // Every type-0 resource that is not a mesh or WAV: name and size.
    print("type 0 resources that are not meshes or speech:\n");
    for (const auto& e : index.entries())
        if (e.type == 0 && !e.isMesh() && !e.isSound())
            print(std::format("  id {} [{} bytes] {} in {}\n", e.id, e.dataSize, e.name, e.container.filename().string()));
    // The level mesh ("Env", type 0 id 0): its header.
    int envShown = 0;
    for (const auto& e : index.entries()) {
        if (!(e.type == 0 && e.id == 0)) continue;
        auto data = asura::ResourceIndex::readData(e);
        if (!data) continue;
        const std::size_t n = 1024;
        print(std::format("--- type 0 id 0 [{} bytes] {} in {}, first {} bytes\n", e.dataSize, e.name, e.container.filename().string(), n));
        hexBlock(*data, n);
        print("  ... last 512 bytes:\n");
        hexBlock(std::span<const std::byte>(*data).subspan(data->size() > 512 ? data->size() - 512 : 0), 512);
        if (++envShown == 1) break;
    }
    // The smallest rigid mesh that has 8 trailing bytes, whole.
    const asura::ResourceEntry* best = nullptr;
    for (const auto& e : index.entries()) {
        if (!(e.type == 0 && e.id == asura::kMeshIdRigid) || (best && e.dataSize >= best->dataSize)) continue;
        auto data = asura::ResourceIndex::readData(e);
        if (!data) continue;
        try {
            const auto m = asura::decodeMesh(e.id, *data);
            if (m.trailingBytes == 8 && !m.vertices.empty()) best = &e;
        } catch (const std::exception&) {}
    }
    if (best) {
        auto data = asura::ResourceIndex::readData(*best);
        print(std::format("--- smallest non-empty rigid mesh with 8 trailing bytes [{} bytes] {}: header and last 64 bytes\n",
                          best->dataSize, best->name));
        if (data) {
            hexBlock(*data, 32);
            hexBlock(std::span<const std::byte>(*data).subspan(data->size() > 64 ? data->size() - 64 : 0), 64);
        }
    }
}

// --- Executable phase: what the original program is made of. Names and
// numbers only (PE header, sections, imported functions, MSVC RTTI class
// names, gameplay-looking strings); no code is copied. See docs/EXECUTABLE.md.
namespace pe {

std::uint32_t u32(const std::vector<std::byte>& b, std::size_t at) {
    if (at + 4 > b.size()) return 0;
    std::uint32_t v;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}
std::uint16_t u16(const std::vector<std::byte>& b, std::size_t at) {
    if (at + 2 > b.size()) return 0;
    std::uint16_t v;
    std::memcpy(&v, b.data() + at, 2);
    return v;
}
std::string cstr(const std::vector<std::byte>& b, std::size_t at, std::size_t max = 256) {
    std::string s;
    for (; at < b.size() && s.size() < max; ++at) {
        const char ch = static_cast<char>(b[at]);
        if (ch == 0) break;
        s += ch;
    }
    return s;
}

struct Section {
    std::string name;
    std::uint32_t va = 0, vsize = 0, rawOff = 0, rawSize = 0, flags = 0;
};

double entropy(std::span<const std::byte> d) {
    if (d.empty()) return 0;
    std::array<std::size_t, 256> n{};
    for (auto x : d) ++n[static_cast<unsigned char>(x)];
    double e = 0;
    for (auto c : n)
        if (c) {
            const double p = static_cast<double>(c) / static_cast<double>(d.size());
            e -= p * std::log2(p);
        }
    return e;
}

std::vector<Section> report(const stdfs::path& path, const std::vector<std::byte>& b) {
    if (b.size() < 64 || b[0] != std::byte{'M'} || b[1] != std::byte{'Z'}) { print("  not an MZ executable\n"); return {}; }
    const std::size_t pe = u32(b, 0x3C);
    if (u32(b, pe) != 0x00004550) { print("  no PE header\n"); return {}; }
    const std::size_t coff = pe + 4;
    const auto machine = u16(b, coff), nsec = u16(b, coff + 2), optSize = u16(b, coff + 16), chars = u16(b, coff + 18);
    const auto stamp = u32(b, coff + 4);
    const std::size_t opt = coff + 20;
    const auto magic = u16(b, opt);
    const bool pe32 = magic == 0x10B;
    const auto entry = u32(b, opt + 16), imageBase = pe32 ? u32(b, opt + 28) : 0;
    const auto subsystem = u16(b, opt + 68);
    const std::size_t dirs = opt + (pe32 ? 96 : 112);
    print(std::format("  machine 0x{:X}, {} sections, timestamp {} (unix), characteristics 0x{:X}, optional magic 0x{:X}\n", machine, nsec,
                      stamp, chars, magic));
    print(std::format("  image base 0x{:X}, entry point RVA 0x{:X}, subsystem {} ({})\n", imageBase, entry, subsystem,
                      subsystem == 2 ? "GUI" : subsystem == 3 ? "console" : "?"));
    std::vector<Section> secs;
    const std::size_t st = opt + optSize;
    for (std::size_t i = 0; i < nsec; ++i) {
        const std::size_t s = st + i * 40;
        Section x;
        x.name = cstr(b, s, 8);
        x.vsize = u32(b, s + 8);
        x.va = u32(b, s + 12);
        x.rawSize = u32(b, s + 16);
        x.rawOff = u32(b, s + 20);
        x.flags = u32(b, s + 36);
        secs.push_back(x);
        const std::size_t end = std::min<std::size_t>(b.size(), std::size_t(x.rawOff) + x.rawSize);
        const auto body = x.rawOff < end ? std::span<const std::byte>(b).subspan(x.rawOff, end - x.rawOff) : std::span<const std::byte>{};
        print(std::format("  section {:<8} va 0x{:08X} vsize 0x{:08X} raw 0x{:08X}+0x{:08X} flags 0x{:08X} entropy {:.2f}{}\n", x.name, x.va,
                          x.vsize, x.rawOff, x.rawSize, x.flags, entropy(body),
                          (entry >= x.va && entry < x.va + std::max(x.vsize, x.rawSize)) ? "  <- entry" : ""));
    }
    auto off = [&](std::uint32_t rva) -> std::size_t {
        for (const auto& s : secs)
            if (rva >= s.va && rva < s.va + std::max(s.vsize, s.rawSize)) return std::size_t(rva - s.va) + s.rawOff;
        return std::size_t(-1);
    };
    const char* dirNames[] = {"export", "import", "resource", "exception", "security", "reloc", "debug", "arch", "globalptr", "tls",
                              "loadconfig", "boundimport", "IAT", "delayimport", "CLR", "reserved"};
    for (int d = 0; d < 16; ++d) {
        const auto rva = u32(b, dirs + d * 8), size = u32(b, dirs + d * 8 + 4);
        if (rva || size) print(std::format("  directory {:<12} rva 0x{:08X} size 0x{:X}\n", dirNames[d], rva, size));
    }
    // Imports: one line per DLL, every named function.
    const auto impRva = u32(b, dirs + 8);
    std::size_t imp = impRva ? off(impRva) : std::size_t(-1);
    for (int guard = 0; imp != std::size_t(-1) && imp + 20 <= b.size() && guard < 256; ++guard, imp += 20) {
        const auto lookup = u32(b, imp), nameRva = u32(b, imp + 12), iat = u32(b, imp + 16);
        if (!nameRva) break;
        const auto nameOff = off(nameRva);
        const std::string dll = nameOff == std::size_t(-1) ? "?" : cstr(b, nameOff);
        std::size_t t = off(lookup ? lookup : iat);
        std::vector<std::string> fns;
        for (int g = 0; t != std::size_t(-1) && t + 4 <= b.size() && g < 4096; ++g, t += 4) {
            const auto v = u32(b, t);
            if (!v) break;
            if (v & 0x80000000u) fns.push_back(std::format("#{}", v & 0xFFFF));
            else {
                const auto h = off(v);
                fns.push_back(h == std::size_t(-1) ? "?" : cstr(b, h + 2));
            }
        }
        print(std::format("  import {} ({}):", dll, fns.size()));
        for (const auto& f : fns) print(" " + f);
        print("\n");
    }
    (void)path;
    return secs;
}

// Printable runs of at least minLen bytes, with their file offsets.
std::vector<std::pair<std::size_t, std::string>> strings(const std::vector<std::byte>& b, std::size_t minLen) {
    std::vector<std::pair<std::size_t, std::string>> out;
    std::string cur;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= b.size(); ++i) {
        const int ch = i < b.size() ? static_cast<unsigned char>(b[i]) : 0;
        if (ch >= 0x20 && ch < 0x7F) {
            if (cur.empty()) start = i;
            cur += static_cast<char>(ch);
        } else {
            if (cur.size() >= minLen) out.emplace_back(start, cur);
            cur.clear();
        }
    }
    return out;
}

} // namespace pe

void executableReport(const stdfs::path& root) {
    std::vector<stdfs::path> exes;
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        const auto ext = fs::toLower(it->path().extension().string());
        if (ext == ".exe" || ext == ".dll") exes.push_back(it->path());
    }
    std::sort(exes.begin(), exes.end());
    for (const auto& p : exes) print(std::format("{} ({} bytes)\n", stdfs::relative(p, root, ec).generic_string(), stdfs::file_size(p, ec)));
    // The game itself: the biggest .exe (Dredd.exe on GOG and Steam).
    stdfs::path game;
    std::uintmax_t best = 0;
    for (const auto& p : exes)
        if (fs::toLower(p.extension().string()) == ".exe" && stdfs::file_size(p, ec) > best) { best = stdfs::file_size(p, ec); game = p; }
    if (game.empty()) { print("no .exe found\n"); return; }
    auto raw = fs::readFile(game);
    if (!raw) { print("cannot read the executable\n"); return; }
    const auto& b = *raw;
    print(std::format("\n=== {} ===\n", game.filename().string()));
    const auto secs = pe::report(game, b);
    for (const auto& p : exes) {
        if (p == game || fs::toLower(p.extension().string()) != ".dll") continue;
        auto d = fs::readFile(p);
        if (!d) continue;
        print(std::format("\n=== {} ===\n", p.filename().string()));
        (void)pe::report(p, *d);
    }

    const auto all = pe::strings(b, 4);
    // MSVC RTTI type descriptors name every polymorphic class (none in the
    // GOG build: report 23).
    std::set<std::string> classes;
    for (const auto& [o, s] : all) {
        for (std::size_t at = 0; (at = s.find(".?A", at)) != std::string::npos; ++at) {
            const auto end = s.find("@@", at);
            if (end != std::string::npos) classes.insert(s.substr(at, end + 2 - at));
        }
    }
    print(std::format("\n=== RTTI class names: {} ===\n", classes.size()));
    for (const auto& c : classes) print("  " + c + "\n");

    // Every ASCII string of 5+ characters in the data sections (not code):
    // console variables, chunk tags, file names, messages, AI state names.
    auto inData = [&](std::size_t off) {
        for (const auto& s : secs)
            if (off >= s.rawOff && off < std::size_t(s.rawOff) + s.rawSize) return (s.flags & 0x20000000u) == 0;
        return false;
    };
    std::size_t shown = 0;
    print("\n=== ASCII strings (5+ chars) in the data sections, file offset first ===\n");
    for (const auto& [o, s] : all) {
        if (s.size() < 5 || !inData(o)) continue;
        ++shown;
        print(std::format("  0x{:07X} {}\n", o, s.size() > 200 ? s.substr(0, 200) + "..." : s));
    }
    print(std::format("{} shown of {} strings in the file\n", shown, all.size()));
    // Every UTF-16 string (console help, menus, messages).
    std::size_t wide = 0;
    print("\n=== UTF-16 strings (4+ chars) ===\n");
    for (std::size_t phase = 0; phase < 2; ++phase) {
        std::string cur;
        std::size_t start = 0;
        for (std::size_t i = phase; i + 1 < b.size(); i += 2) {
            const int lo = static_cast<unsigned char>(b[i]), hi = static_cast<unsigned char>(b[i + 1]);
            if (hi == 0 && lo >= 0x20 && lo < 0x7F) {
                if (cur.empty()) start = i;
                cur += static_cast<char>(lo);
                continue;
            }
            if (cur.size() >= 4 && inData(start)) { print(std::format("  0x{:07X} {}\n", start, cur)); ++wide; }
            cur.clear();
        }
    }
    print(std::format("{} UTF-16 strings\n", wide));

    // The float constant pool at the start of .rdata (Ghidra's _DAT_005e4xxx
    // .. _DAT_005e8xxx in the timer and movement code): every 4-byte value
    // that reads as an ordinary float, by virtual address.
    const std::uint32_t imageBase = 0x400000;
    print("\n=== float constants, VA 0x5E4000..0x600000 (value as float; as double when it starts a plausible one; an address not listed holds 0 or no float) ===\n");
    std::size_t floats = 0;
    for (std::uint32_t va = 0x5E4000; va < 0x600000; va += 4) {
        std::size_t off = std::size_t(-1);
        for (const auto& sec : secs)
            if (va - imageBase >= sec.va && va - imageBase < sec.va + sec.rawSize) off = va - imageBase - sec.va + sec.rawOff;
        if (off == std::size_t(-1) || off + 8 > b.size()) continue;
        const auto v = pe::u32(b, off);
        float f;
        std::memcpy(&f, &v, 4);
        double d;
        std::memcpy(&d, b.data() + off, 8);
        const bool fl = v != 0 && std::isfinite(f) && std::fabs(f) >= 1e-6f && std::fabs(f) <= 1e7f;
        const bool db = std::isfinite(d) && std::fabs(d) >= 1e-6 && std::fabs(d) <= 1e7 && (va % 8) == 0;
        if (!fl && !db) continue;
        ++floats;
        std::string line = std::format("  0x{:08X}", va);
        if (fl) line += std::format("  {:.9g}", f);
        if (db) line += std::format("  (double {:.12g})", d);
        print(line + "\n");
    }
    print(std::format("{} values\n", floats));

    // The globals the player movement code reads (docs/EXECUTABLE_MAP.md),
    // by name, so their values need no searching. A .data global that the
    // game sets at run time reads as its starting value here.
    struct Named { std::uint32_t va; const char* what; };
    static constexpr Named kNamed[] = {
        {0x61FF58, "gravity added to the body's y velocity per second"},
        {0x5E4970, "jump: change to y velocity"},
        {0x5EFF20, "forward run speed (full stick)"},
        {0x5EFF24, "backward and sideways speed"},
        {0x5EFF2C, "walk acceleration per second"},
        {0x5E494C, "speed scale when body flag 2, 4 or 8 is set (crouch? unconfirmed)"},
        {0x5EEB6C, "stick axis scale"},
        {0x5EEB78, "turn axis scale"},
        {0x5EEB60, "input age limit"},
        {0x5EEBD0, "player timer threshold A"},
        {0x5E7A80, "player timer threshold B"},
        {0x5EF75C, "fall height before slowdown"},
        {0x5EF760, "fall slowdown scale"},
        {0x5E4738, "ground contact normal y"},
        {0x5E4734, "flat ground normal y"},
        {0x67D3FC, "turn sensitivity (run-time setting)"},
    };
    print("\n=== player movement globals, by name ===\n");
    for (const auto& n : kNamed) {
        std::size_t off = std::size_t(-1);
        bool bss = false;
        for (const auto& sec : secs) {
            const std::uint32_t rva = n.va - imageBase;
            if (rva >= sec.va && rva < sec.va + std::max(sec.rawSize, sec.vsize)) {
                if (rva - sec.va < sec.rawSize) off = rva - sec.va + sec.rawOff;
                else bss = true;
            }
        }
        if (off == std::size_t(-1) || off + 4 > b.size()) {
            print(std::format("  0x{:08X}  {}  {}\n", n.va, bss ? "(zero at start: set at run time)" : "(not in the file)", n.what));
            continue;
        }
        const auto v = pe::u32(b, off);
        float f;
        std::memcpy(&f, &v, 4);
        print(std::format("  0x{:08X}  {:.9g}  (0x{:08X})  {}\n", n.va, f, v, n.what));
    }

    // The character name table (pointers to names, by the index an NPC
    // template's `character` holds): to check game::kCharacterNames.
    auto fileOffset = [&](std::uint32_t va) -> std::size_t {
        for (const auto& sec : secs) {
            const std::uint32_t rva = va - imageBase;
            if (rva >= sec.va && rva < sec.va + sec.rawSize) return rva - sec.va + sec.rawOff;
        }
        return std::size_t(-1);
    };
    auto cstringAt = [&](std::uint32_t va) -> std::string {
        const auto off = fileOffset(va);
        if (off == std::size_t(-1)) return {};
        std::string out;
        for (std::size_t i = off; i < b.size() && out.size() < 64; ++i) {
            const auto ch = static_cast<char>(b[i]);
            if (ch == 0) return out;
            if (ch < 0x20 || ch > 0x7E) return {};
            out += ch;
        }
        return {};
    };
    print("\n=== character name table at 0x00615738 (index: name; ours in brackets when it differs) ===\n");
    std::size_t mismatches = 0, entries = 0;
    for (std::uint32_t i = 0; i < 200; ++i) {
        const auto off = fileOffset(0x615738 + i * 4);
        if (off == std::size_t(-1) || off + 4 > b.size()) break;
        const auto ptr = pe::u32(b, off);
        const auto name = cstringAt(ptr);
        if (name.empty()) break;
        ++entries;
        const auto ours = game::characterName(i);
        if (ours != name) ++mismatches;
        print(std::format("  {:3}: {}{}\n", i, name, ours == name ? std::string() : std::format("  [ours: {}]", ours)));
    }
    print(std::format("{} entries, {} differ from game/CharacterNames.hpp\n", entries, mismatches));

    // The HUD's sprite slots (FUN_004e06f0 fills them at start): 12-byte
    // entries from 0x6158D0 to 0x615B64, {name hash, sprite index, name
    // pointer}; the HUD code asks FUN_00407820 for slot +4 of an entry. The
    // names come from the file; the hash and index are filled at run time.
    // Then the words up to 0x615C40 (the HUD reads 0x615BF8..0x615C14 as
    // pairs).
    // Stored message lists: FUN_00443cd0 maps a list id to one of two
    // stores by u16 ranges, low ends at 0x5E577C, high ends at 0x5E5780.
    if (const auto at = fileOffset(0x5E577C); at != std::size_t(-1) && at + 8 <= b.size()) {
        auto u16 = [&](std::size_t o) { return static_cast<unsigned>(b[o]) | (static_cast<unsigned>(b[o + 1]) << 8); };
        print(std::format("\n=== stored list id ranges (0x5E577C): store 0 {}..{}, store 1 {}..{} ===\n", u16(at), u16(at + 4), u16(at + 2),
                          u16(at + 6)));
    }
    // A gun's clip size (0x4EEF60 returns one data word per weapon id; the
    // player gets clip x spare clips rounds, 0x4ABD80 and message 0x802F).
    {
        static constexpr std::pair<std::uint32_t, const char*> kClips[]{
            {0x5F2984, "4..9 Lawgiver"}, {0x5F2200, "10 pistol"}, {0x5F1D80, "11 Judge shotgun"}, {0x5F2104, "12, 13 Law Rod"},
            {0x5F23B8, "14 Spit Gun"},   {0x5F2000, "15 Las Rifle"}, {0x5F2498, "16 Stump Gun"},  {0x5F1CA0, "17 grenade launcher"},
            {0x5F22E8, "20 ?"},          {0x5F1F18, "22 Las Pistol"}};
        print("\n=== gun clip sizes (0x4EEF60): VA, weapon, word as int and as float ===\n");
        for (const auto& [va, what] : kClips) {
            const auto at = fileOffset(va);
            if (at == std::size_t(-1) || at + 4 > b.size()) {
                print(std::format("  0x{:X} {}: not in the file\n", va, what));
                continue;
            }
            std::uint32_t w = 0;
            std::memcpy(&w, b.data() + at, 4);
            print(std::format("  0x{:X} {}: {} ({:g})\n", va, what, static_cast<std::int32_t>(w), std::bit_cast<float>(w)));
        }
    }
    // The Lawgiver's ammunition types (0x4F6390 cycles type = (type +- 1) mod 6,
    // id 4 + type, and copies four per-type words into the gun: +0x30 from
    // 0x5F2924, +0x34 from 0x615D0C, +0x28 from 0x5F2954, +0x2C from
    // 0x5F296C; 0x5F293C is compared with the rounds, 0x5F299C names a sound
    // per type; 0x5F2988 is the shared word at +0x24).
    {
        static constexpr std::pair<std::uint32_t, const char*> kTables[]{{0x5F2924, "+0x30"}, {0x615D0C, "+0x34"}, {0x5F2954, "+0x28"},
                                                                         {0x5F296C, "+0x2C"}, {0x5F293C, "rounds test"}, {0x5F299C, "sound"}};
        print("\n=== Lawgiver ammunition types (0x4F6390): table, field, then types 0..5 as int / float ===\n");
        for (const auto& [va, what] : kTables) {
            std::string line = std::format("  0x{:X} {}:", va, what);
            for (std::uint32_t t = 0; t < 6; ++t) {
                const auto at = fileOffset(va + t * 4);
                if (at == std::size_t(-1) || at + 4 > b.size()) { line += " -"; continue; }
                const auto w = pe::u32(b, at);
                line += std::format(" {}/{:g}", static_cast<std::int32_t>(w), std::bit_cast<float>(w));
            }
            print(line + "\n");
        }
        if (const auto at = fileOffset(0x5F2988); at != std::size_t(-1) && at + 4 <= b.size())
            print(std::format("  0x5F2988 +0x24: {} ({:g})\n", static_cast<std::int32_t>(pe::u32(b, at)), std::bit_cast<float>(pe::u32(b, at))));
    }
    print("\n=== HUD sprite slots at 0x006158D0 (entry: VA of its index word, name) ===\n");
    for (std::uint32_t va = 0x6158D0; va < 0x615B64; va += 12) {
        const auto off = fileOffset(va);
        if (off == std::size_t(-1) || off + 12 > b.size()) break;
        const auto ptr = pe::u32(b, off + 8);
        const auto name = cstringAt(ptr);
        print(std::format("  0x{:08X}: {}  (words 0x{:08X} 0x{:08X})\n", va + 4, name.empty() ? std::format("ptr 0x{:08X}", ptr) : name,
                          pe::u32(b, off), pe::u32(b, off + 4)));
    }
    print("words 0x615B64..0x615D00 (the HUD's positions and sizes):");
    for (std::uint32_t va = 0x615B64; va < 0x615D00; va += 4) {
        const auto off = fileOffset(va);
        if (off == std::size_t(-1) || off + 4 > b.size()) break;
        const auto v = pe::u32(b, off);
        float fv; std::memcpy(&fv, &v, 4);
        const auto n = cstringAt(v);
        print(std::format("{}0x{:08X}={}", (va - 0x615B64) % 32 ? " " : "\n  ", v,
                          !n.empty() ? "\"" + n + "\"" : (std::isfinite(fv) && std::fabs(fv) > 1e-4f && std::fabs(fv) < 1e5f) ? std::format("{:g}f", fv) : std::to_string(v)));
    }
    print("\n");
    // The cutscene letterbox's aspects (FUN_00468330): 0x613D14 the
    // screen's, 0x613E9C the cinematic one (its value is not in the export).
    for (const std::uint32_t va : {0x613D14u, 0x613E9Cu}) {
        const auto off = fileOffset(va);
        if (off == std::size_t(-1) || off + 4 > b.size()) continue;
        const auto v = pe::u32(b, off);
        print(std::format("letterbox word 0x{:X} = {:g} (0x{:08X}){}\n", va, std::bit_cast<float>(v), v,
                          va == 0x613E9Cu ? " (cinematic aspect; ours guesses 16/9)" : " (screen aspect at startup)"));
    }
    // Breaking (0x41F9E0, 0x4B1D20): the random spread's factors and the
    // target's arrival distance and time step (not in the export).
    {
        static constexpr std::pair<std::uint32_t, const char*> kBreak[]{
            {0x5E4448, "rand % 100001 scale"}, {0x5E47A0, "start spread (no bounds) x"}, {0x5E4758, "start spread (no bounds) -"},
            {0x5E4840, "push spread x"}, {0x5E483C, "push spread -"}, {0x5E44E4, "target arrival (distance squared)"}, {0x61F884, "target step (dt?)"}};
        for (const auto& [va, what] : kBreak) {
            const auto off = fileOffset(va);
            if (off == std::size_t(-1) || off + 4 > b.size()) continue;
            const auto v = pe::u32(b, off);
            print(std::format("break word 0x{:X} = {:g} (0x{:08X}) {}\n", va, std::bit_cast<float>(v), v, what));
        }
    }
    // HUD int tables: 0x5F10E4, 0x5F1124 and the scope ticks at 0x5F1170.
    print("ints 0x5F10E0..0x5F11C0 (HUD tables):");
    for (std::uint32_t va = 0x5F10E0; va < 0x5F11C0; va += 4) {
        const auto off = fileOffset(va);
        if (off == std::size_t(-1) || off + 4 > b.size()) break;
        const auto v = pe::u32(b, off);
        float fv; std::memcpy(&fv, &v, 4);
        print(std::format("{}{}", (va - 0x5F10E0) % 32 ? " " : std::format("\n  0x{:08X}:", va),
                          (v > 0x10000 && std::isfinite(fv) && std::fabs(fv) > 1e-4f && std::fabs(fv) < 1e5f) ? std::format("{:g}f", fv) : std::to_string(static_cast<std::int32_t>(v))));
    }
    print("\n");

    // The use system (docs/SCRIPTING.md section 8): the pickup prompt radius,
    // the use and use-kind methods (slots 6 and 7) of the mover, NPC and
    // placed-object vtables with their first code bytes, and the NPC reply
    // functions whose pushed speech ids the decompiler dropped.
    {
        const auto off = fileOffset(0x61572C);
        if (off != std::size_t(-1) && off + 4 <= b.size()) {
            const auto v = pe::u32(b, off);
            float fv; std::memcpy(&fv, &v, 4);
            print(std::format("pickup prompt radius 0x61572C = {:g}f (0x{:08X})\n", fv, v));
        }
        auto code = [&](std::uint32_t va, std::size_t n) {
            const auto o = fileOffset(va);
            std::string hex;
            for (std::size_t i = 0; o != std::size_t(-1) && i < n && o + i < b.size(); ++i) hex += std::format("{}{:02X}", i % 32 ? " " : "\n      ", static_cast<unsigned>(b[o + i]));
            return hex;
        };
        // The door wrapper's other vtables (set by its constructor 0x4B4E60):
        // slot 6 of 0x5EF360 is the loader the factory calls; its code shows
        // where the object flags word (+0x28, bit 0 = usable) is read.
        for (std::uint32_t vt : {0x5EF34Cu, 0x5EF350u, 0x5EF360u}) {
            const auto o = fileOffset(vt);
            if (o == std::size_t(-1) || o + 32 > b.size()) continue;
            std::string row = std::format("door vtable 0x{:08X}:", vt);
            for (std::size_t k = 0; k < 8; ++k) row += std::format(" {}=0x{:08X}", k, pe::u32(b, o + k * 4));
            print(row + "\n");
            for (std::size_t k = 0; k < 8; ++k) {
                const auto t = pe::u32(b, o + k * 4);
                if (t >= 0x401000 && t < 0x5C0000) print(std::format("    slot {} code:{}\n", k, code(t, 0x60)));
            }
        }
        for (std::uint32_t vt : {0x5EF380u, 0x5F0398u, 0x5EF5BCu, 0x5EF240u, 0x5EF400u, 0x5EF524u, 0x5EF640u, 0x5F08D4u}) {
            const auto o = fileOffset(vt);
            if (o == std::size_t(-1) || o + 40 > b.size()) continue;
            std::string row = std::format("vtable 0x{:08X}:", vt);
            for (std::size_t k = 0; k < 10; ++k) row += std::format(" {}=0x{:08X}", k, pe::u32(b, o + k * 4));
            print(row + "\n");
            for (std::size_t k : {6u, 7u}) print(std::format("    slot {} code:{}\n", k, code(pe::u32(b, o + k * 4), vt == 0x5F0398u ? 0x240u : 128u)));
        }
        // The NPC brain's order queries the use methods call, and the NPC's
        // list sender (0x4CF970).
        print(std::format("NPC brain order queries 0x547EF0..0x548300:{}\n", code(0x547EF0, 0x548300 - 0x547EF0)));
        print(std::format("NPC list sender 0x4CF970..0x4CFA40:{}\n", code(0x4CF970, 0xD0)));
        print(std::format("NPC reply functions 0x535930..0x535F40:{}\n", code(0x535930, 0x535F40 - 0x535930)));
        // The tannoy (ENTI 0x8016, constructor 0x4B8370) posts 0x8067 to its
        // own id on message 3; the method that plays it is not in the export.
        // And the in-game "second tab" page 0x1D (FUN_0048D6B0, vtable
        // 0x5EC758), which the Tab binding opens in single player: its draw
        // method should show the objectives. Every slot, with code.
        for (std::uint32_t vt : {0x5EF6D0u, 0x5EF6B0u, 0x5EF6A0u, 0x5EC758u}) {
            const auto o = fileOffset(vt);
            if (o == std::size_t(-1) || o + 64 > b.size()) continue;
            std::string row = std::format("vtable 0x{:08X}:", vt);
            for (std::size_t k = 0; k < 16; ++k) row += std::format(" {}=0x{:08X}", k, pe::u32(b, o + k * 4));
            print(row + "\n");
            for (std::size_t k = 0; k < 16; ++k) {
                const auto t = pe::u32(b, o + k * 4);
                if (t >= 0x401000 && t < 0x5C0000) print(std::format("    slot {} code:{}\n", k, code(t, 0xC0)));
            }
        }
        // Objectives (docs/OBJECTIVES.md): the containers', nodes' and the
        // marker's vtables, 16 slots each with 0x400 bytes of code for the
        // slots the spec needs most (0x5EFF34 slot 1, each server kind's
        // reader +0x20 and evaluator +0x3C), and page 0x1D's draw method.
        {
            const std::uint32_t tables[] = {0x5EFF34u, 0x5EEB7Cu, 0x5F6D38u, 0x5F6D50u, 0x5F6DA8u, 0x5F6DE8u, 0x5F6AA8u, 0x5F6A68u, 0x5F6B20u,
                                            0x5F6B98u, 0x5F6C10u, 0x5F6C88u, 0x5F6F18u, 0x5F6E68u, 0x5F6950u, 0x5F6EA8u, 0x5F6EE0u, 0x5F6AE8u,
                                            0x5F6A30u, 0x5F697Cu, 0x5F6B60u, 0x5F6BD8u, 0x5F6C50u, 0x5F6CC8u, 0x5F6D00u, 0x5F0F34u};
            std::set<std::uint32_t> dumped;
            for (const auto vt : tables) {
                const auto o = fileOffset(vt);
                if (o == std::size_t(-1) || o + 64 > b.size()) continue;
                std::string row = std::format("objectives vtable 0x{:08X}:", vt);
                for (std::size_t k = 0; k < 16; ++k) row += std::format(" {}=0x{:08X}", k, pe::u32(b, o + k * 4));
                print(row + "\n");
                static const std::set<std::uint32_t> kServer = {0x5F6D50u, 0x5F6DA8u, 0x5F6DE8u, 0x5F6AA8u, 0x5F6A68u, 0x5F6B20u,
                                                                0x5F6B98u, 0x5F6C10u, 0x5F6C88u, 0x5F6F18u, 0x5F6E68u};
                const bool server = kServer.contains(vt);
                for (std::size_t k : {1u, 8u, 15u}) { // byte offsets 4, 0x20, 0x3C
                    if (k == 1 && vt != 0x5EFF34u && vt != 0x5EEB7Cu && vt != 0x5F0F34u) continue;
                    if (k != 1 && !server) continue;
                    const auto t = pe::u32(b, o + k * 4);
                    if (t < 0x401000 || t >= 0x5C0000 || !dumped.insert(t).second) continue;
                    print(std::format("    slot {} (0x{:X}) code:{}\n", k, t, code(t, 0x400)));
                }
            }
            print(std::format("page 0x1D draw 0x48D8E0..0x48DD00:{}\n", code(0x48D8E0, 0x420)));
            std::string fl = "objectives floats:";
            for (const auto va : {0x5E7A80u, 0x5F16F0u, 0x5F1168u, 0x5ED880u, 0x5E473Cu, 0x5EC53Cu, 0x5EC540u, 0x5EC538u}) {
                const auto o = fileOffset(va);
                if (o == std::size_t(-1) || o + 4 > b.size()) continue;
                fl += std::format(" 0x{:X}={:g}", va, std::bit_cast<float>(pe::u32(b, o)));
            }
            print(fl + "\n");
        }
        // NPC orders (docs/SCRIPTING.md 6a): the 40 order classes the
        // factory 0x5473F0 builds, by type, with their vtables (from the
        // constructors). Slot 3 (+0xC) reads an order from the level's AI
        // block: its code gives each order's layout. The say order (5,
        // 0x5F4B6C) gets every slot, for its update and its end. Then the
        // prop's (type 7) other vtables, whose slot 1 is the death the
        // 0x8007 handler 0x4B8E10 calls.
        {
            const std::uint32_t orderTables[] = {0x5F4B0Cu, 0x5F4B24u, 0x5F4B3Cu, 0x5F4D1Cu, 0x5F4B54u, 0x5F4B6Cu, 0x5F4B9Cu, 0x5F4B84u,
                                                 0x5F4BB4u, 0x5F4D04u, 0x5F4BE4u, 0x5F4BFCu, 0x5F4F38u, 0x5F4F68u, 0x5F4C14u, 0x5F4C2Cu,
                                                 0x5F4C44u, 0x5F4C5Cu, 0x5F4C74u, 0x5F4C8Cu, 0x5F4CA4u, 0x5F4F80u, 0x5F4F98u, 0x5F4CBCu,
                                                 0x5F4BCCu, 0x5F4CD4u, 0x5F4F50u, 0x5F4E04u, 0x5F4DD0u, 0x5F4FB0u, 0x5F4DB0u, 0x5F4D3Cu,
                                                 0x5F4D60u, 0x5F4EDCu, 0x5F499Cu, 0x5F4FC8u, 0x5F4FE0u, 0x5F4CECu, 0x5F4EBCu, 0x5F4F00u};
            std::set<std::uint32_t> seen;
            for (std::size_t type = 0; type < std::size(orderTables); ++type) {
                const auto vt = orderTables[type];
                const auto o = fileOffset(vt);
                if (o == std::size_t(-1) || o + 24 > b.size()) continue;
                std::string row = std::format("order {} (0x{:X}) vtable 0x{:08X}:", type, type, vt);
                for (std::size_t k = 0; k < 6; ++k) row += std::format(" {}=0x{:08X}", k, pe::u32(b, o + k * 4));
                print(row + "\n");
                for (std::size_t k = 0; k < 6; ++k) {
                    if (k != 3 && type != 5) continue;
                    const auto t = pe::u32(b, o + k * 4);
                    if (t < 0x401000 || t >= 0x5C0000 || !seen.insert(t).second) continue;
                    print(std::format("    slot {} (0x{:X}) code:{}\n", k, t, code(t, type == 5 ? 0x300u : 0x180u)));
                }
            }
            for (std::uint32_t vt : {0x5EF59Cu, 0x5EF58Cu}) {
                const auto o = fileOffset(vt);
                if (o == std::size_t(-1) || o + 40 > b.size()) continue;
                std::string row = std::format("prop vtable 0x{:08X}:", vt);
                for (std::size_t k = 0; k < 10; ++k) row += std::format(" {}=0x{:08X}", k, pe::u32(b, o + k * 4));
                print(row + "\n");
                for (std::size_t k = 0; k < 4; ++k) {
                    const auto t = pe::u32(b, o + k * 4);
                    if (t < 0x401000 || t >= 0x5C0000 || !seen.insert(t).second) continue;
                    print(std::format("    slot {} (0x{:X}) code:{}\n", k, t, code(t, 0x100)));
                }
            }
        }
        // The animation tables' name lists (0x42D560 numbers a stance by
        // them): stances (7), rows (46), columns (12) and the HUD's three.
        for (const auto& [va, n] : std::initializer_list<std::pair<std::uint32_t, std::size_t>>{{0x613D48u, 7}, {0x613D68u, 46}, {0x613E20u, 12}, {0x613E50u, 3}}) {
            const auto o = fileOffset(va);
            if (o == std::size_t(-1) || o + n * 4 > b.size()) continue;
            std::string row = std::format("names at 0x{:08X}:", va);
            for (std::size_t k = 0; k < n; ++k) row += std::format(" {}:{}", k, cstringAt(pe::u32(b, o + k * 4)));
            print(row + "\n");
        }
    }

    // The music track table: pointers to "action\\*.wav" / "tension\\*.wav"
    // names. The level code plays a track by number (FUN_004271e0), so the
    // number is the index in this table. Every run of such pointers is shown.
    auto vaOf = [&](std::size_t off) -> std::uint32_t {
        for (const auto& sec : secs)
            if (off >= sec.rawOff && off < sec.rawOff + sec.rawSize) return static_cast<std::uint32_t>(imageBase + sec.va + (off - sec.rawOff));
        return 0;
    };
    auto isTrack = [&](std::uint32_t va) {
        const auto n = cstringAt(va);
        return n.size() > 4 && n.ends_with(".wav") && (n.starts_with("action\\") || n.starts_with("tension\\"));
    };
    print("\n=== music track tables (runs of pointers to the track names) ===\n");
    std::size_t runs = 0;
    for (std::size_t off = 0; off + 4 <= b.size(); off += 4) {
        if (!isTrack(pe::u32(b, off))) continue;
        // a run: back up to its first entry is not needed, we start at the first hit
        std::size_t end = off;
        while (end + 4 <= b.size() && isTrack(pe::u32(b, end))) end += 4;
        if ((end - off) / 4 >= 4) {
            ++runs;
            print(std::format("table at 0x{:08X}, {} entries:\n", vaOf(off), (end - off) / 4));
            for (std::size_t k = off; k < end; k += 4) print(std::format("  {:3}: {}\n", (k - off) / 4, cstringAt(pe::u32(b, k))));
        }
        off = end;
    }
    if (!runs) print("no table found\n");
    // Whether track numbers start at 0 or 1: the words just before the
    // table (a null or non-name first slot means track n is entry n - 1),
    // and the code of the track opener FUN_00426d40, which indexes it.
    {
        const auto at = fileOffset(0x5F3898 - 12);
        if (at != std::size_t(-1) && at + 16 <= b.size()) {
            print("words before the table (0x5F388C..0x5F389B):");
            for (std::size_t k = 0; k < 16; k += 4) {
                const auto v = pe::u32(b, at + k);
                const auto n = cstringAt(v);
                print(std::format(" 0x{:08X}{}", v, n.empty() ? std::string() : " \"" + n + "\""));
            }
            print("\n");
        }
        const auto code = fileOffset(0x426D40);
        if (code != std::size_t(-1) && code + 96 <= b.size()) {
            print("FUN_00426d40 code bytes:");
            for (std::size_t k = 0; k < 96; ++k) print(std::format("{}{:02X}", k % 32 ? " " : "\n  ", static_cast<unsigned>(b[code + k])));
            print("\n");
        }
    }

    // Who starts music. The Ghidra export holds only what Ghidra made into
    // functions, so the menus' callbacks (LAB_ addresses) are not in it.
    // This reads the machine code itself: every direct call (E8 rel32) to the
    // music player 0x4271E0, the fade-out 0x426FE0 or the track opener
    // 0x426D40, every 4-byte word that holds one of those addresses (pointer tables, push/mov of the address), and
    // every call to the message maker 0x43F630 with 0x35 or 0x8035 pushed in
    // the 24 bytes before it. Each with the 64 bytes before the call (the
    // pushed arguments: track, loop, fade) and 8 after.
    {
        print("\n=== music calls in the machine code (direct calls, address words, 0x35 messages) ===\n");
        auto bytesAround = [&](std::size_t off, std::size_t after = 13) {
            std::string h;
            const std::size_t from = off >= 64 ? off - 64 : 0;
            for (std::size_t k = from; k < off + after && k < b.size(); ++k)
                h += std::format("{}{:02X}", k == off ? " | " : " ", static_cast<unsigned>(b[k]));
            return h;
        };
        // The code a call sits in: back to the int3 padding before it
        // (functions start 16-byte aligned after CC bytes), and every word
        // that points there (a vtable slot or a stored callback).
        auto whereIs = [&](std::size_t secStart, std::size_t off) {
            std::size_t start = off;
            while (start > secStart && !(static_cast<unsigned char>(b[start - 1]) == 0xCC && (vaOf(start) & 0xF) == 0)) --start;
            const auto startVa = vaOf(start);
            std::string refs;
            for (std::size_t w = 0; w + 4 <= b.size(); w += 4)
                if (pe::u32(b, w) == startVa) refs += std::format(" 0x{:08X}", vaOf(w));
            print(std::format("    in code from 0x{:08X}; words pointing there:{}\n", startVa, refs.empty() ? " none" : refs));
        };
        std::size_t calls = 0, words = 0, messages = 0;
        for (const auto& sec : secs) {
            if (!(sec.flags & 0x20000000u)) continue; // executable sections only
            const std::size_t end = std::min<std::size_t>(b.size(), std::size_t(sec.rawOff) + sec.rawSize);
            for (std::size_t off = sec.rawOff; off + 5 <= end; ++off) {
                if (static_cast<unsigned char>(b[off]) != 0xE8) continue;
                const auto site = vaOf(off);
                const auto target = static_cast<std::uint32_t>(site + 5 + static_cast<std::int32_t>(pe::u32(b, off + 1)));
                if (target == 0x4271E0 || target == 0x426FE0 || target == 0x426D40) {
                    ++calls;
                    const char* what = target == 0x4271E0 ? "play 0x4271E0" : target == 0x426FE0 ? "fade out 0x426FE0" : "open track 0x426D40";
                    print(std::format("  call {} at 0x{:08X}:{}\n", what, site, bytesAround(off)));
                    whereIs(sec.rawOff, off);
                } else if (target == 0x43F630) {
                    bool music = false;
                    for (std::size_t k = off >= 24 ? off - 24 : 0; k + 2 <= off; ++k) {
                        const auto op = static_cast<unsigned char>(b[k]), v = static_cast<unsigned char>(b[k + 1]);
                        if (op == 0x6A && v == 0x35) music = true;
                        if (op == 0x68 && k + 5 <= off && v == 0x35 && static_cast<unsigned char>(b[k + 3]) == 0 &&
                            static_cast<unsigned char>(b[k + 4]) == 0 && (b[k + 2] == std::byte{0} || b[k + 2] == std::byte{0x80}))
                            music = true;
                    }
                    if (music) {
                        ++messages;
                        // 48 bytes after: how the payload is filled (the music cue
                        // entity at 0x4479A0 copies its fields here).
                        print(std::format("  message 0x35? call 0x43F630 at 0x{:08X}:{}\n", site, bytesAround(off, 48)));
                        whereIs(sec.rawOff, off);
                    }
                }
            }
        }
        for (std::size_t off = 0; off + 4 <= b.size(); ++off) {
            const auto v = pe::u32(b, off);
            if (v != 0x4271E0 && v != 0x426FE0 && v != 0x426D40) continue;
            ++words;
            print(std::format("  word 0x{:08X} at file 0x{:X} (VA 0x{:08X}):{}\n", v, off, vaOf(off), bytesAround(off)));
        }
        print(std::format("{} direct calls, {} address words, {} possible 0x35 messages\n", calls, words, messages));
        // The fade used when a game starts (FUN_00491880 fades the music
        // over DAT_00613eb0): its starting value in the file.
        if (const auto at = fileOffset(0x613EB0); at != std::size_t(-1) && at + 4 <= b.size()) {
            const auto v = pe::u32(b, at);
            float f;
            std::memcpy(&f, &v, 4);
            print(std::format("DAT_00613eb0 (start-game music fade) in the file: 0x{:08X} = {:g}\n", v, f));
        } else {
            print("DAT_00613eb0: not in the file (zero-filled data)\n");
        }
    }
}

// ENTI: one entity per chunk, grouped by the u16 type at +4 (report 24),
// with the placement block found by shape (asura::decodeENTI); the save
// games' own types in full; and the start points (STPS) of every level.
void entityReport(const stdfs::path& root) {
    struct Item {
        std::string file;
        bool save = false;
        asura::Entity e;
        std::vector<std::byte> raw;
    };
    std::vector<Item> items;
    std::vector<std::pair<std::string, std::vector<std::byte>>> plrd;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto name = path.filename().string();
        const bool save = fs::toLower(path.extension().string()) == ".dsg";
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            if (tag == "plrd") plrd.emplace_back(std::format("{} v{}", name, c.version), std::vector<std::byte>(c.payload.begin(), c.payload.end()));
            if (tag != "ENTI") continue;
            try {
                Item it{name, save, asura::decodeENTI(c.payload), std::vector<std::byte>(c.payload.begin(), c.payload.end())};
                items.push_back(std::move(it));
            } catch (const std::exception&) {
            }
        }
    });
    auto words = [](const std::vector<std::byte>& p, std::size_t maxWords) {
        std::string s;
        for (std::size_t i = 0; i + 4 <= p.size() && i / 4 < maxWords; i += 4) {
            const auto v = pe::u32(p, i);
            float f;
            std::memcpy(&f, &v, 4);
            const bool niceFloat = std::isfinite(f) && std::fabs(f) > 1e-4f && std::fabs(f) < 1e6f;
            if (niceFloat && v > 0x10000) s += std::format(" {:.4g}f", f);
            else s += std::format(" {}", v);
        }
        if (p.size() / 4 > maxWords) s += " ...";
        return s;
    };
    struct Group {
        std::size_t count = 0, placed = 0, inSaves = 0;
        std::map<std::size_t, int> sizes, offsets, offsetsFromEnd;
        std::map<float, int> values;
        std::set<std::string> files, names;
        std::vector<const Item*> samples;
    };
    std::map<std::uint32_t, Group> groups;
    for (const auto& it : items) {
        auto& g = groups[it.e.type];
        ++g.count;
        if (it.save) ++g.inSaves;
        g.files.insert(it.file);
        ++g.sizes[it.raw.size()];
        if (it.e.placed) {
            ++g.placed;
            ++g.offsets[it.e.placementOffset];
            ++g.offsetsFromEnd[it.raw.size() - it.e.placementOffset];
            ++g.values[it.e.placementValue];
        }
        if (!it.e.name.empty() && g.names.size() < 40) g.names.insert(it.e.name);
        // Samples from different files.
        bool newFile = true;
        for (const auto* s : g.samples) newFile &= s->file != it.file;
        if (g.samples.size() < 4 && newFile) g.samples.push_back(&it);
    }
    print(std::format("{} ENTI chunks, {} types (u16 at +4)\n", items.size(), groups.size()));
    std::map<std::uint16_t, int> flagCounts;
    for (const auto& it : items) ++flagCounts[it.e.flags];
    print(std::format("flags (u16 at +6): {} distinct, 0 in {}\n", flagCounts.size(), flagCounts[0]));
    auto hist = [](const auto& m, int maxN) {
        std::string s;
        int k = 0;
        for (const auto& [key, n] : m) {
            if (++k > maxN) { s += " ..."; break; }
            s += std::format(" {}x{}", key, n);
        }
        return s;
    };
    for (const auto& [type, g] : groups) {
        print(std::format("\n-- type 0x{:04X} ({}): {} chunks ({} in saves) in {} files, placed {}; sizes:{}\n", type, type, g.count, g.inSaves,
                          g.files.size(), g.placed, hist(g.sizes, 10)));
        if (g.placed) {
            print(std::format("   placement offset:{}  from end:{}  value after rotation:{}\n", hist(g.offsets, 8), hist(g.offsetsFromEnd, 8),
                              hist(g.values, 8)));
        }
        if (!g.names.empty()) {
            print("   names:");
            for (const auto& n : g.names) print(" " + n);
            print("\n");
        }
        for (const auto* sm : g.samples) {
            print(std::format("   {} id {} [{}]:{}\n", sm->file, sm->e.id, sm->raw.size(), words(sm->raw, 72)));
            if (sm->e.placed) {
                print(std::format("      at {:.2f} {:.2f} {:.2f}, rotation {:.3f} {:.3f} {:.3f} {:.3f} (yaw {:.1f} deg)\n", sm->e.position[0],
                                  sm->e.position[1], sm->e.position[2], sm->e.rotation[0], sm->e.rotation[1], sm->e.rotation[2],
                                  sm->e.rotation[3], asura::entityYaw(sm->e.rotation) * 57.29578f));
            }
        }
    }
    print("\nENTI types per file:\n");
    std::map<std::string, std::map<std::uint32_t, int>> perFile;
    for (const auto& it : items) ++perFile[it.file][it.e.type];
    for (const auto& [file, m] : perFile) {
        print("  " + file + ":");
        for (const auto& [t, n] : m) print(std::format(" 0x{:X}:{}", t, n));
        print("\n");
    }

    // Save-only entities in full (game state: report 24 found no position).
    std::set<std::uint32_t> levelTypes;
    for (const auto& it : items)
        if (!it.save) levelTypes.insert(it.e.type);
    print("\nsave-only entity types in full:\n");
    for (const auto& it : items) {
        if (!it.save || levelTypes.count(it.e.type)) continue;
        print(std::format("  {} id {} type 0x{:X} [{}]:{}\n", it.file, it.e.id, it.e.type, it.raw.size(), words(it.raw, 300)));
    }

    // Start points per level.
    print("\nSTPS start points (index: position, yaw in degrees, matrix middle row):\n");
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        std::vector<asura::StartPoint> pts;
        for (const auto& c : a.chunks)
            if (c.tagString() == "STPS") {
                try { pts.push_back(asura::decodeSTPS(c.version, c.payload)); } catch (const std::exception& ex) { print(std::format("  {}: {}\n", path.filename().string(), ex.what())); }
            }
        if (pts.empty()) return;
        std::sort(pts.begin(), pts.end(), [](const auto& x, const auto& y) { return x.index < y.index; });
        print(std::format("  {} ({}):", path.filename().string(), pts.size()));
        for (const auto& sp : pts)
            print(std::format(" [{}: {:.2f} {:.2f} {:.2f}, {:.0f}, {:.2f} {:.2f} {:.2f}]", sp.index, sp.position[0], sp.position[1], sp.position[2],
                              sp.yaw() * 57.29578f, sp.rotation[3], sp.rotation[4], sp.rotation[5]));
        print("\n");
    });
    print(std::format("\nplrd: {} chunks, all words (int, or float when it looks like one)\n", plrd.size()));
    for (const auto& [where, p] : plrd) print(std::format("  {} [{}]:{}\n", where, p.size(), words(p, 32)));
}


// The front end: the game's string table (Misc/English.asr, by id), and the
// static tables in Dredd.exe that the Ghidra export cannot show (menu item
// records, default keys, layout constants), with each label's text. Facts
// for docs/FRONTEND.md; nothing here is copied into the engine as data.
// Level materials: the MTRL after the level's TEXT list maps each Env
// material to a texture and carries its flags (bit 2: alpha blended).
void levelMaterialReport(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const asura::Chunk* longest = nullptr;
        std::size_t longestCount = 0, longestAt = 0;
        bool hasEmod = false;
        for (std::size_t k = 0; k < a.chunks.size(); ++k) {
            const auto& c = a.chunks[k];
            if (c.tagString() == "EMOD") hasEmod = true;
            if (c.tagString() != "TEXT") continue;
            try {
                const auto n = asura::decodeTEXT(c).names.size();
                if (n > longestCount) { longestCount = n; longest = &c; longestAt = k; }
            } catch (const std::exception&) {}
        }
        if (!hasEmod || !longest) return;
        std::string line = std::format("{}: TEXT {} names", path.filename().string(), longestCount);
        bool found = false;
        for (std::size_t k = longestAt + 1; k < a.chunks.size(); ++k) {
            const auto& c = a.chunks[k];
            const auto tag = c.tagString();
            if (tag == "TEXT") break;
            if (tag == "TXFL") {
                try {
                    const auto f = asura::decodeTXFL(c).flags;
                    std::map<std::uint32_t, int> h;
                    for (auto v : f) ++h[v];
                    line += std::format(", TXFL v{} {}:", c.version, f.size());
                    for (const auto& [v, n] : h) line += std::format(" 0x{:X}x{}", v, n);
                } catch (const std::exception& ex) { line += std::format(", TXFL error {}", ex.what()); }
            }
            if (tag != "MTRL") continue;
            try {
                const auto m = asura::decodeMTRL(c).entries;
                std::size_t remapped = 0, outOfRange = 0;
                std::map<std::uint32_t, int> flags;
                for (std::size_t e = 0; e < m.size(); ++e) {
                    remapped += m[e].slot != e;
                    outOfRange += m[e].slot != 0xFFFFFFFFu && m[e].slot >= longestCount;
                    ++flags[m[e].flags];
                }
                line += std::format(", MTRL v{} {} materials ({} not identity, {} past the list), flags:", c.version, m.size(), remapped, outOfRange);
                for (const auto& [v, n] : flags) line += std::format(" 0x{:X}x{}", v, n);
            } catch (const std::exception& ex) { line += std::format(", MTRL error {}", ex.what()); }
            found = true;
            break;
        }
        if (!found) line += ", no MTRL after it";
        print(line + "\n");
    });
}

// Doors, characters and other props are not in the level mesh: entities
// place them. To find how an entity names its model, every u32 of every
// ENTI is matched against the hashes of the rigid meshes (and their SHAP
// collision shapes), and every embedded string against resource names.
void entityModelReport(const stdfs::path& root) {
    std::map<std::uint32_t, std::string> hashes; // mesh hash -> a name for it
    std::set<std::string> resourceNames;          // lower case, no extension, no folders
    auto stem = [](std::string n) {
        n = fs::toLower(n);
        if (const auto slash = n.find_last_of("\\/"); slash != std::string::npos) n = n.substr(slash + 1);
        if (const auto dot = n.rfind('.'); dot != std::string::npos) n = n.substr(0, dot);
        return n;
    };
    struct Ent { std::string file; std::uint16_t type; std::vector<std::byte> raw; };
    std::vector<Ent> ents;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            try {
                if (tag == "SHAP") {
                    const auto sh = asura::decodeSHAP(c.payload);
                    hashes.emplace(sh.meshHash, "SHAP " + sh.sourcePath);
                } else if (tag == "RSCF") {
                    auto res = asura::parseResource(c);
                    if (!res.resource) continue;
                    const auto& r = *res.resource;
                    if (!r.name.empty()) resourceNames.insert(stem(r.name));
                    if (r.type == 0 && asura::isMeshId(r.unknown)) {
                        const auto m = asura::decodeMesh(r.unknown, r.data);
                        if (m.kind == asura::Mesh::Kind::Rigid) hashes.emplace(m.nameHash, std::format("rigid mesh in {}", path.filename().string()));
                        if (!m.name.empty()) resourceNames.insert(stem(m.name));
                    }
                } else if (tag == "ENTI" && c.payload.size() >= 8) {
                    Ent e{path.filename().string(), 0, std::vector<std::byte>(c.payload.begin(), c.payload.end())};
                    e.type = static_cast<std::uint16_t>(pe::u32(e.raw, 4) & 0xFFFF);
                    ents.push_back(std::move(e));
                }
            } catch (const std::exception&) {
            }
        }
    });
    print(std::format("{} mesh hashes, {} resource names, {} entities\n", hashes.size(), resourceNames.size(), ents.size()));
    struct Hit { int count = 0; std::set<std::string> examples; };
    std::map<std::pair<std::uint16_t, std::size_t>, Hit> hashHits; // (type, offset)
    std::map<std::uint16_t, Hit> nameHits;
    std::map<std::uint16_t, int> perType;
    for (const auto& e : ents) {
        ++perType[e.type];
        for (std::size_t o = 0; o + 4 <= e.raw.size(); o += 4) {
            const auto v = pe::u32(e.raw, o);
            if (v < 0x10000) continue;
            if (auto it = hashes.find(v); it != hashes.end()) {
                auto& h = hashHits[{e.type, o}];
                ++h.count;
                if (h.examples.size() < 3) h.examples.insert(std::format("{} 0x{:08X} {}", e.file, v, it->second));
            }
        }
        // embedded strings of 4+ printable characters
        std::string cur;
        for (std::size_t k = 0; k <= e.raw.size(); ++k) {
            const char ch = k < e.raw.size() ? static_cast<char>(e.raw[k]) : '\0';
            if (ch >= 0x20 && ch < 0x7F) { cur += ch; continue; }
            if (cur.size() >= 4 && resourceNames.count(stem(cur))) {
                auto& h = nameHits[e.type];
                ++h.count;
                if (h.examples.size() < 6) h.examples.insert(e.file + " '" + cur + "'");
            }
            cur.clear();
        }
    }
    print("Entity words that are a mesh hash (type, byte offset: hits / entities of the type):\n");
    for (const auto& [key, h] : hashHits) {
        print(std::format("  type 0x{:04X} +{}: {} / {}\n", key.first, key.second, h.count, perType[key.first]));
        for (const auto& x : h.examples) print("      " + x + "\n");
    }
    // What the engine uses: decodeENTI's model hash (the 40-byte tail).
    std::map<std::uint16_t, std::pair<int, int>> decoded; // type -> (has a hash, hash is a mesh)
    for (const auto& e : ents) {
        try {
            const auto d = asura::decodeENTI(e.raw);
            if (!d.modelHash) continue;
            auto& [has, mesh] = decoded[e.type];
            ++has;
            mesh += hashes.count(d.modelHash) ? 1 : 0;
        } catch (const std::exception&) {}
    }
    print("decodeENTI model hash (type: with a tail hash, of which a known mesh / entities of the type):\n");
    for (const auto& [type, v] : decoded) print(std::format("  type 0x{:04X}: {} {} / {}\n", type, v.first, v.second, perType[type]));
    print("Entity strings that name a resource (type: hits / entities of the type):\n");
    for (const auto& [type, h] : nameHits) {
        print(std::format("  type 0x{:04X}: {} / {}\n", type, h.count, perType[type]));
        for (const auto& x : h.examples) print("      " + x + "\n");
    }
}

// NPC templates (Misc/NPCTemps.asr "npct"): every template with the model
// its character index picks, whether that PCChars file exists, and the
// first records whole, for the fields still unknown.
void npcReport(const stdfs::path& root) {
    std::set<std::string> pcchars;
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec))
        if (!ec && it->is_regular_file(ec) && fs::toLower(it->path().parent_path().filename().string()) == "pcchars")
            pcchars.insert(fs::toLower(it->path().stem().string()));
    bool found = false;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        for (const auto& c : a.chunks) {
            if (c.tagString() != "npct") continue;
            found = true;
            print(std::format("npct v{} [{} bytes] in {}\n", c.version, c.payload.size(), path.filename().string()));
            std::vector<asura::NpcTemplate> ts;
            try { ts = asura::decodeNPCT(c.version, c.payload); } catch (const std::exception& ex) { print(std::string("  decode failed: ") + ex.what() + "\n"); continue; }
            std::size_t withModel = 0;
            std::map<std::uint32_t, int> f24;
            for (std::size_t i = 0; i < ts.size(); ++i) {
                const auto& t = ts[i];
                const std::string model(game::characterName(t.character));
                const bool has = !model.empty() && pcchars.count(fs::toLower(model));
                withModel += has ? 1 : 0;
                ++f24[t.field24];
                print(std::format("  {:3} {:<40} char {:3} {:<24} {} +24 {:3} +28 {:g}\n", i, t.name, t.character, model.empty() ? "?" : model,
                                  has ? "ok  " : "MISSING", t.field24, t.field28));
            }
            print(std::format("{} templates, {} with a PCChars model; +0x24 values:", ts.size(), withModel));
            for (const auto& [v, n] : f24) print(std::format(" {}x{}", v, n));
            print("\n");
            for (std::size_t i = 0; i < ts.size() && i < 4; ++i) {
                print(std::format("  record {} '{}':\n", i, ts[i].name));
                hexBlock(ts[i].raw, ts[i].raw.size(), "    ");
            }
        }
    });
    if (!found) print("no npct chunk found\n");
}

// The first-person weapon: every chunk of PCChars/Lawgiver.asr, the parts of
// each mesh with their bounds, and the start of the skeleton chunks (HSKN,
// HMPT, HSBB), so the parts can be attached to their bones.
void hudWeaponReport(const stdfs::path& root) {
    bool found = false;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = fs::toLower(path.filename().string());
        if (file.find("lawgiver") == std::string::npos && file.find("dreddrightarm") == std::string::npos) return;
        found = true;
        print(std::format("{}: {} chunks\n", path.filename().string(), a.chunks.size()));
        std::map<std::string, int> shown;
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            print(std::format("  {} v{} [{} bytes]\n", tag, c.version, c.payload.size()));
            if (tag == "RSCF") {
                try {
                    auto res = asura::parseResource(c);
                    if (!res.resource) continue;
                    const auto& r = *res.resource;
                    print(std::format("    resource type {} id {} '{}' {} bytes\n", r.type, r.unknown, r.name, r.data.size()));
                    if (r.type != 0 || !asura::isMeshId(r.unknown)) continue;
                    const auto m = asura::decodeMesh(r.unknown, r.data);
                    print(std::format("    mesh '{}': {} vertices, {} indices, {} parts, relative {}\n", m.name, m.vertices.size(), m.indices.size(),
                                      m.parts.size(), m.partIndicesRelative));
                    std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
                    for (const auto& v : m.vertices)
                        for (std::size_t i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], v.pos[i]); hi[i] = std::max(hi[i], v.pos[i]); }
                    if (!m.vertices.empty())
                        print(std::format("    bounds ({:.3f} {:.3f} {:.3f}) .. ({:.3f} {:.3f} {:.3f})\n", lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]));
                    for (std::size_t pi = 0; pi < m.parts.size() && pi < 64; ++pi) {
                        const auto& part = m.parts[pi];
                        std::array<float, 3> pl{1e30f, 1e30f, 1e30f}, ph{-1e30f, -1e30f, -1e30f};
                        for (std::uint32_t k = part.vertexStart; k < part.vertexStart + part.vertexCount && k < m.vertices.size(); ++k)
                            for (std::size_t i = 0; i < 3; ++i) { pl[i] = std::min(pl[i], m.vertices[k].pos[i]); ph[i] = std::max(ph[i], m.vertices[k].pos[i]); }
                        print(std::format("      part {:2}: material {:2} vertices {:5}+{:4} indices {:5}+{:4}", pi, part.material, part.vertexStart,
                                          part.vertexCount, part.indexStart, part.indexCount));
                        if (part.vertexCount) print(std::format("  ({:.3f} {:.3f} {:.3f}) .. ({:.3f} {:.3f} {:.3f})", pl[0], pl[1], pl[2], ph[0], ph[1], ph[2]));
                        print("\n");
                    }
                    if (!m.vertices.empty()) {
                        print("    first vertex record:\n");
                        hexBlock(r.data, std::min<std::size_t>(r.data.size(), 256), "      ");
                    }
                } catch (const std::exception& ex) { print(std::string("    decode failed: ") + ex.what() + "\n"); }
            } else if ((tag == "HSKN" || tag == "HMPT" || tag == "HSBB") && shown[tag]++ < 3) {
                hexBlock(c.payload, 768, "    ");
            }
        }
    });
    if (!found) print("no Lawgiver.asr found\n");
}

// Every record of the placed object types whose fields are not known yet
// (0x8016 looks like the pickups: weapons, ammo, medi-paks), one line each:
// the words before the placement block, the position, and the words between
// the placement and the 40-byte tail. Then, per type, how often each value of
// the first two words occurs, so the kinds can be told apart.
void pickupReport(const stdfs::path& root) {
    const std::uint16_t types[] = {0x8016, 0x8004, 0x8009, 0x8010, 0x0015};
    auto word = [](const std::vector<std::byte>& p, std::size_t at) {
        const auto v = pe::u32(p, at);
        float f;
        std::memcpy(&f, &v, 4);
        const float a = std::fabs(f);
        if (v != 0 && std::isfinite(f) && a > 1e-3f && a < 1e6f && (v & 0x7F800000u) != 0) return std::format("{:g}f", f);
        return std::to_string(v);
    };
    for (const auto type : types) {
        print(std::format("== ENTI 0x{:04X} ==\n", type));
        std::map<std::string, int> first, second;
        int count = 0;
        forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
            const auto file = path.filename().string();
            // The level's sound names (SNDN), to test whether a record's
            // second word is a sound id (0x8016 reads like a sound emitter:
            // an id and two distance pairs).
            std::map<std::uint32_t, std::string> soundNames;
            for (const auto& c : a.chunks)
                if (c.tagString() == "SNDN")
                    try { for (auto& n : asura::decodeSNDN(c.payload)) soundNames[n.id] = n.path; } catch (const std::exception&) {}
            for (const auto& c : a.chunks) {
                if (c.tagString() != "ENTI" || c.payload.size() < 8) continue;
                const std::vector<std::byte> raw(c.payload.begin(), c.payload.end());
                if (static_cast<std::uint16_t>(pe::u32(raw, 4) & 0xFFFF) != type) continue;
                asura::Entity e;
                try { e = asura::decodeENTI(c.payload); } catch (const std::exception&) { continue; }
                ++count;
                const std::size_t end = e.placed ? e.placementOffset : c.payload.size();
                std::string line = std::format("  {:<14} id {:6} flags 0x{:04X} [{}]:", file, e.id, e.flags, c.payload.size());
                for (std::size_t at = 8; at + 4 <= end; at += 4) line += " " + word(raw, at);
                if (e.placed) {
                    line += std::format(" | at {:.2f} {:.2f} {:.2f} |", e.position[0], e.position[1], e.position[2]);
                    const std::size_t tail = c.payload.size() >= 40 ? c.payload.size() - 40 : c.payload.size();
                    for (std::size_t at = e.placementOffset + 36; at + 4 <= tail; at += 4) line += " " + word(raw, at);
                    if (e.modelHash) line += std::format(" | model 0x{:08X}", e.modelHash);
                }
                if (raw.size() >= 16) {
                    const auto id = pe::u32(raw, 12);
                    if (auto it = soundNames.find(id); it != soundNames.end()) line += " | sndn " + it->second;
                    else if (!soundNames.empty()) line += " | sndn none";
                }
                print(line + "\n");
                if (end >= 16) {
                    ++first[word(raw, 8)];
                    ++second[word(raw, 8) + " " + word(raw, 12)];
                }
            }
        });
        print(std::format("  {} records; first word:", count));
        for (const auto& [v, n] : first) print(std::format(" {}x{}", v, n));
        print("\n  first two words:");
        for (const auto& [v, n] : second) print(std::format(" [{}]x{}", v, n));
        print("\n");
    }
}

// Animation tables (ATBL) decoded: per file every table's stance and size,
// and for the first table of each stance its rows (column 0) and columns
// (row 0), so the row and column meanings can be read off.
void animationTableReport(const stdfs::path& root) {
    std::set<std::string> shown;
    std::size_t tables = 0, failed = 0, withTrailing = 0;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        std::string line;
        for (const auto& c : a.chunks) {
            if (c.tagString() != "ATBL") continue;
            ++tables;
            asura::AnimationTable t;
            try { t = asura::decodeATBL(c); } catch (const std::exception& e) {
                ++failed;
                line += std::format("\n    failed: {}", e.what());
                continue;
            }
            withTrailing += t.trailing ? 1 : 0;
            line += std::format("\n    {} / {}{} / {}: {} x {}{}", t.set, t.master, t.slave() ? " of " + t.parent : std::string(), t.stance, t.rows, t.columns,
                                t.trailing ? std::format(", {} trailing bytes", t.trailing) : std::string());
            if (t.cells.empty() || !shown.insert(t.master + "|" + t.stance).second) continue;
            if (t.set == "HUD") {
                // The first-person arms: every cell (rows: actions; columns:
                // HUD weapon ids), as game/ViewArms reads them.
                for (std::uint32_t i = 0; i < t.rows; ++i) {
                    line += std::format("\n      row {}:", i);
                    for (std::uint32_t j = 0; j < t.columns; ++j)
                        if (!t.cell(i, j).empty()) line += std::format(" {}:{}", j, t.cell(i, j));
                }
                continue;
            }
            std::string rows, cols;
            for (std::uint32_t i = 0; i < t.rows; ++i) rows += std::format(" {}:{}", i, t.cell(i, 0).empty() ? "-" : t.cell(i, 0));
            for (std::uint32_t j = 0; j < t.columns; ++j) cols += std::format(" {}:{}", j, t.cell(0, j).empty() ? "-" : t.cell(0, j));
            line += "\n      rows (column 0):" + rows + "\n      columns (row 0):" + cols;
        }
        if (!line.empty()) print(std::format("--- {}{}\n", path.filename().string(), line));
    });
    print(std::format("{} tables, {} failed, {} with trailing bytes\n", tables, failed, withTrailing));
}

// Where story levels start their music: message 0x35 is the only way in
// (FUN_0043c9d0) and no SMSG holds one, so this looks for a message record
// laid out as SMSG stores them (u16 id 0x35 or 0x8035, u16 size 6 or 8, u32
// target, f32 fade 0..60, u8 track 1..42, u8 loop 0/1) in every chunk
// that is not geometry, and groups the cutscene events (CTEV) by type.
// NAV1 as asura::decodeNAV1 reads it: per level the counts, whether the
// links are symmetric, the link words b and c and the u16 lists; SP_00's
// nodes in full, with a path across the level.
// Lifts (ENTI 0x15): the path follower's fields and stops as decoded, and
// whether the placement sits on the path's point at its position (the
// engine places the model there and moves it by the difference).
// Breakables: which meshes name a FRAG set (their SHAP's last word), the
// sets themselves, and per level how many props (ENTI 7) and targets
// (0x8007) stand on such a mesh, with health (the float after the rotation).
void breakablesReport(const stdfs::path& root) {
    std::map<std::string, std::map<std::uint32_t, std::uint32_t>> keyOf;     // level -> mesh -> FRAG key
    std::map<std::string, std::map<std::uint32_t, asura::FragmentSet>> sets; // level -> key -> set
    std::size_t shapes = 0, keyed = 0, bad = 0;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        for (const auto& c : a.chunks) {
            try {
                if (c.tagString() == "SHAP") {
                    const auto sb = asura::shapeBreak(c.payload);
                    ++shapes;
                    if (sb.fragKey) {
                        ++keyed;
                        keyOf[file][sb.meshHash] = sb.fragKey;
                    }
                } else if (c.tagString() == "FRAG") {
                    auto f = asura::decodeFRAG(c.payload);
                    sets[file][f.key] = std::move(f);
                }
            } catch (const std::exception&) {
                ++bad;
            }
        }
    });
    print(std::format("{} SHAP, {} name a FRAG set; {} chunks not decoded\n", shapes, keyed, bad));
    for (const auto& [file, byKey] : sets)
        for (const auto& [key, f] : byKey) {
            std::string list;
            for (const auto& e : f.entries)
                list += std::format(" [0x{:08X} at ({:.2f} {:.2f} {:.2f}) flags {} x{}]", e.meshHash, e.offset[0], e.offset[1], e.offset[2], e.flags, e.pieces);
            print(std::format("  {:<12} FRAG 0x{:08X}: {} entries, replacement 0x{:08X}:{}\n", file, key, f.entries.size(), f.replacement(), list));
        }
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        if (!file.starts_with("SP_") && !file.starts_with("sp_")) return;
        std::size_t props = 0, breakable = 0;
        std::map<float, std::size_t> healths;
        for (const auto& c : a.chunks) {
            if (c.tagString() != "ENTI" || c.payload.size() < 8) continue;
            try {
                const auto e = asura::decodeENTI(c.payload);
                if (e.type != 7 && e.type != asura::kTargetEntity) continue;
                const auto lk = keyOf.find(file);
                const auto it = lk == keyOf.end() ? decltype(lk->second.end()){} : lk->second.find(e.modelHash);
                const bool has = lk != keyOf.end() && it != lk->second.end();
                if (e.type == asura::kTargetEntity) {
                    std::string pts;
                    for (const auto& q : e.targetPoints) pts += std::format(" ({:.2f} {:.2f} {:.2f} speed {:g})", q[0], q[1], q[2], q[3]);
                    print(std::format("  {:<12} target {} {}: mode {} point {}, health {:g}, mesh 0x{:08X} {}, events {}, points{}\n", file, e.id,
                                      e.target ? "decoded" : "NOT decoded", e.targetMode, e.targetPoint, e.placementValue, e.modelHash,
                                      has ? std::format("FRAG 0x{:08X}", it->second) : std::string("no FRAG set"), e.events.size(), pts));
                    continue;
                }
                ++props;
                if (has) {
                    ++breakable;
                    ++healths[e.placementValue];
                }
            } catch (const std::exception&) {
            }
        }
        std::string hs;
        for (const auto& [h, n] : healths) hs += std::format(" {:g}x{}", h, n);
        print(std::format("  {:<12} props {}, on a mesh with a FRAG set {} (health:{})\n", file, props, breakable, hs));
    });
}

void liftReport(const stdfs::path& root) {
    std::size_t total = 0, decoded = 0, onPath = 0, buttons = 0, pickups = 0, pickupsDecoded = 0, spawners = 0, spawnersDecoded = 0;
    std::map<std::uint32_t, std::size_t> spawnerKinds;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        for (const auto& c : a.chunks) {
            if (c.tagString() != "ENTI" || c.payload.size() < 8) continue;
            try {
                const auto e = asura::decodeENTI(c.payload);
                if (e.type == asura::kButtonEntity) {
                    print(std::format("  {:<12} button {:6} at ({:.2f} {:.2f} {:.2f}) {} timer {:g} sound {} flags 0x{:X} list {} / {}; model 0x{:08X} multi-part 0x{:08X} clip 0x{:08X} word 0x{:08X}, events {}\n",
                                      file, e.id, e.position[0], e.position[1], e.position[2], e.button ? "decoded" : "NOT decoded", e.buttonTimer,
                                      e.buttonSound, e.buttonFlags, e.buttonList, e.buttonListOff, e.modelHash, e.modelHier, e.modelAnim, e.modelExtra,
                                      e.events.size()));
                    ++buttons;
                    continue;
                }
                if (e.type == asura::kPickupEntity) {
                    ++pickups;
                    pickupsDecoded += e.pickup ? 1 : 0;
                    print(std::format("  {:<12} pickup {:6} at ({:.2f} {:.2f} {:.2f}) {}: version {} kind {} ({}) rounds {}; model 0x{:08X} multi-part 0x{:08X} clip 0x{:08X}\n",
                                      file, e.id, e.position[0], e.position[1], e.position[2], e.pickup ? "decoded" : "NOT decoded", e.pickupVersion,
                                      e.pickupKind, game::weaponName(game::pickupWeapon(e.pickupKind)), e.pickupRounds, e.modelHash, e.modelHier, e.modelAnim));
                    continue;
                }
                if (e.type == asura::kSpawnerEntity) {
                    // Item spawners: in full for the story levels, else counted by kind.
                    ++spawners;
                    spawnersDecoded += e.spawner ? 1 : 0;
                    ++spawnerKinds[e.spawnerKind];
                    if (file.starts_with("SP_") || file.starts_with("sp_"))
                        print(std::format("  {:<12} item spawner {:6} at ({:.2f} {:.2f} {:.2f}) {}: kind {} ({})\n", file, e.id, e.position[0], e.position[1],
                                          e.position[2], e.spawner ? "decoded" : "NOT decoded", e.spawnerKind,
                                          game::weaponName(game::pickupWeapon(e.spawnerKind))));
                    continue;
                }
                if (e.type != asura::kLiftEntity) continue;
                ++total;
                std::string line = std::format("  {:<12} id {:6} placement +{} at ({:.2f} {:.2f} {:.2f})", file, e.id, e.placementOffset, e.position[0],
                                               e.position[1], e.position[2]);
                if (e.lift) {
                    ++decoded;
                    game::LiftPath p;
                    p.stops = e.liftStops;
                    p.position = e.liftPosition;
                    const auto at = p.point();
                    const float gap = std::hypot(at[0] - e.position[0], at[1] - e.position[1], at[2] - e.position[2]);
                    onPath += gap < 0.01f ? 1 : 0;
                    line += std::format(" speed {:g} flags 0x{:X} target {} position {:g} sounds {} {} {} stops", e.liftSpeed, e.liftFlags, e.liftTarget,
                                        e.liftPosition, e.liftSounds[0], e.liftSounds[1], e.liftSounds[2]);
                    for (const auto& st : e.liftStops) line += std::format(" ({:.2f} {:.2f} {:.2f})", st[0], st[1], st[2]);
                    line += std::format(" placement {:.3f} from the path point, events {}", gap, e.events.size());
                } else {
                    line += " not decoded; words:";
                    for (std::size_t k = 8; k + 4 <= c.payload.size() && k < 120; k += 4) {
                        std::uint32_t v;
                        std::memcpy(&v, c.payload.data() + k, 4);
                        line += std::format(" {:08X}", v);
                    }
                }
                print(line + "\n");
            } catch (const std::exception&) {}
        }
    });
    print(std::format("{} lifts, {} decoded, {} placed on their path point; {} buttons (ENTI 0x17); {} pickups (ENTI 8), {} decoded\n", total, decoded, onPath,
                      buttons, pickups, pickupsDecoded));
    std::string kinds;
    for (const auto& [k, n] : spawnerKinds) kinds += std::format(" {} ({}) x{}", k, game::weaponName(game::pickupWeapon(k)), n);
    print(std::format("{} item spawners (ENTI 0x801C), {} decoded; kinds:{}\n", spawners, spawnersDecoded, kinds));
}

// SP_00's weapon table (markers 100058, 100237 and 100238 stand along it;
// the tannoys say "Take your Lawgiver", "pick up the Arbitrator shotgun",
// "get the Lawrod Rifle"): every chunk of the file holding three floats
// within 2 units of one of those points (y also tried mirrored), with its
// words, to find what the guns are.
// The meshes in each gun's own file (PCChars/<file>.asr): the engine draws
// an item spawner's gun by the multi-part one whose name does not start
// with "HUD" (ours), so this shows which that is.
void gunModelReport(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto stem = fs::toLower(path.stem().string());
        bool gunFile = false;
        for (const auto& w : game::kWeapons) gunFile |= fs::toLower(std::string(w.file)) == stem;
        if (!gunFile) return;
        std::string row = path.filename().string() + ":";
        for (const auto& c : a.chunks) {
            if (c.tagString() != "RSCF") continue;
            const auto res = asura::parseResource(c);
            if (!res.resource || res.resource->type != 0) continue;
            const auto id = res.resource->unknown;
            row += std::format(" '{}' ({})", res.resource->name, id == asura::kMeshIdMulti ? "multi-part" : id == 1 ? "skinned" : std::format("id {}", id));
        }
        print(row + "\n");
    });
}

void tableGunReport(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = fs::toLower(path.filename().string());
        if (file != "sp_00.pc") return;
        std::vector<std::pair<std::uint32_t, std::array<float, 3>>> points;
        for (const auto& c : a.chunks) {
            if (c.tagString() != "ENTI" || c.payload.size() < 8) continue;
            std::uint32_t id = 0;
            std::memcpy(&id, c.payload.data(), 4);
            if (id != 100058 && id != 100237 && id != 100238) continue;
            if (const auto m = asura::decodeMarker(c.payload)) points.emplace_back(id, m->position);
        }
        for (const auto& [id, p] : points) print(std::format("  marker {} at {:.2f} {:.2f} {:.2f}\n", id, p[0], p[1], p[2]));
        std::size_t hits = 0;
        for (const auto& c : a.chunks) {
            const auto& d = c.payload;
            for (std::size_t o = 0; o + 12 <= d.size(); o += 4) {
                float v[3];
                std::memcpy(v, d.data() + o, 12);
                std::uint32_t near = 0;
                for (const auto& [id, p] : points) {
                    const bool x = std::fabs(v[0] - p[0]) < 2.0f, z = std::fabs(v[2] - p[2]) < 2.0f;
                    if (x && z && (std::fabs(v[1] - p[1]) < 2.0f || std::fabs(-v[1] - p[1]) < 2.0f)) near = id;
                }
                if (!near) continue;
                ++hits;
                std::string line = std::format("  {} v{} [{} bytes] at +{} near marker {}:", c.tagString(), c.version, d.size(), o, near);
                if (c.tagString() == "ENTI" && d.size() >= 8) {
                    std::uint32_t id = 0, type = 0;
                    std::memcpy(&id, d.data(), 4);
                    std::memcpy(&type, d.data() + 4, 4);
                    line += std::format(" id {} type 0x{:X} |", id, type & 0xFFFF);
                }
                for (std::size_t k = 0; k + 4 <= d.size() && k < 200; k += 4) {
                    std::uint32_t w = 0;
                    std::memcpy(&w, d.data() + k, 4);
                    const float f = std::bit_cast<float>(w);
                    line += (std::isfinite(f) && std::fabs(f) > 1e-3f && std::fabs(f) < 1e5f && (w & 0x7F800000) != 0) ? std::format(" {:g}f", f) : std::format(" {}", w);
                }
                print(line + "\n");
                break; // one line per chunk
            }
            if (hits > 60) break;
        }
        print(std::format("{} chunks near the table\n", hits));
    });
}

void navigationReport(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        for (const auto& c : a.chunks) {
            if (c.tagString() != "NAV1") continue;
            try {
                const auto g = asura::decodeNAV1(c.version, c.payload);
                std::size_t links = 0, list = 0, oneWay = 0, selfList = 0;
                std::map<std::uint16_t, std::size_t> bs;
                std::map<std::uint32_t, std::size_t> flags;
                float minC = 1e30f, maxC = -1e30f;
                for (std::size_t i = 0; i < g.nodes.size(); ++i) {
                    const auto& n = g.nodes[i];
                    links += n.links.size();
                    list += n.list.size();
                    ++flags[n.flags];
                    for (const auto& l : n.links) {
                        ++bs[l.b];
                        const float f = std::bit_cast<float>(l.c);
                        minC = std::min(minC, f);
                        maxC = std::max(maxC, f);
                        if (l.node < g.nodes.size()) {
                            const auto& back = g.nodes[l.node].links;
                            if (std::none_of(back.begin(), back.end(), [&](const asura::NavLink& k) { return k.node == i; })) ++oneWay;
                        }
                    }
                    if (n.list.size() == g.nodes.size()) ++selfList;
                }
                std::string bText, fText;
                for (const auto& [b, k] : bs) if (bText.size() < 200) bText += std::format(" {}x{}", b, k);
                for (const auto& [f, k] : flags) if (fText.size() < 200) fText += std::format(" 0x{:X}x{}", f, k);
                print(std::format("{} NAV1 v{}: {} nodes, {} records, {} links ({} one-way, {} not to a node), {} list entries ({} nodes list every node), "
                                  "link b:{}, link c as float {:g}..{:g}, node flags:{}, tree header {} {} {} {} {} {}\n",
                                  file, c.version, g.nodes.size(), g.recordCount, links, oneWay, g.badLinks, list, selfList, bText, minC, maxC, fText,
                                  g.treeHeader[0], g.treeHeader[1], g.treeHeader[2], g.treeHeader[3], g.treeHeader[4], g.treeHeader[5]));
                if (fs::toLower(file) != "sp_00.pc") continue;
                for (std::size_t i = 0; i < g.nodes.size(); ++i) {
                    const auto& n = g.nodes[i];
                    std::string ls;
                    for (const auto& l : n.links) ls += std::format(" {}(b {} c {:g})", l.node, l.b, std::bit_cast<float>(l.c));
                    std::string li;
                    for (std::size_t k = 0; k < n.list.size() && k < 24; ++k) li += std::format(" {}", n.list[k]);
                    print(std::format("  node {}: ({:.2f} {:.2f} {:.2f}) r {:.2f} flags 0x{:X}, links:{} | list {}:{}{}\n", i, n.position[0], n.position[1],
                                      n.position[2], n.radius, n.flags, ls, n.list.size(), li, n.list.size() > 24 ? " ..." : ""));
                }
                if (g.nodes.size() > 1) {
                    const auto way = game::findNavPath(g, 0, static_cast<int>(g.nodes.size() - 1));
                    std::string w;
                    for (const auto k : way) w += std::format(" {}", k);
                    print(std::format("  path from node 0 to node {}:{}\n", g.nodes.size() - 1, way.empty() ? std::string(" none") : w));
                }
            } catch (const std::exception& ex) {
                print(std::format("{} NAV1 v{} [{} bytes]: {}\n", file, c.version, c.payload.size(), ex.what()));
            }
        }
    });
}

void musicSourceReport(const stdfs::path& root) {
    static const std::set<std::string> skip = {"EMOD", "NAV1", "RSCF", "HCAN", "HSKN", "SHAP", "MLIN", "LITE", "TXFL", "TEXT", "MTRL", "esfx"};
    std::size_t hits = 0;
    std::map<std::uint32_t, std::vector<std::string>> events;
    std::map<std::uint32_t, std::size_t> eventCount;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            const std::vector<std::byte> raw(c.payload.begin(), c.payload.end());
            if (tag == "CTEV" && raw.size() >= 4) {
                const auto type = pe::u32(raw, 0);
                ++eventCount[type];
                auto& list = events[type];
                if (list.size() < 6) {
                    std::string hex;
                    for (std::size_t i = 0; i < raw.size() && i < 96; ++i) hex += std::format(" {:02X}", static_cast<unsigned>(raw[i]));
                    list.push_back(std::format("{} [{}]:{}", file, raw.size(), hex));
                }
            }
            if (skip.count(tag) || raw.size() < 14) continue;
            for (std::size_t at = 0; at + 14 <= raw.size(); at += 2) {
                const auto id = static_cast<std::uint16_t>(pe::u32(raw, at) & 0xFFFF);
                if ((id & 0x7FFF) != 0x35) continue;
                const auto size = static_cast<std::uint16_t>(pe::u32(raw, at) >> 16);
                if (size != 6 && size != 8) continue;
                const auto bits = pe::u32(raw, at + 8);
                float fade;
                std::memcpy(&fade, &bits, 4);
                const auto track = static_cast<unsigned>(raw[at + 12]), loop = static_cast<unsigned>(raw[at + 13]);
                if (!(fade >= 0 && fade <= 60) || track < 1 || track > 42 || loop > 1) continue;
                ++hits;
                print(std::format("  {} {} v{} +{}: id 0x{:X} target {} fade {:g} track {} ({}) loop {}\n", file, tag, c.version, at, id,
                                  pe::u32(raw, at + 4), fade, track, game::musicTableName(track), loop));
            }
        }
    });
    print(std::format("{} music records found\n\ncutscene events (CTEV) by type:\n", hits));
    for (const auto& [type, list] : events) {
        print(std::format("  type {}: {} events\n", type, eventCount[type]));
        for (const auto& l : list) print("    " + l + "\n");
    }
}

// Menu music: the front end never calls the music player (only the credits
// page does) and nothing in the executable builds message 0x35, so the menu's
// music has to come from data. This dumps what the menu's own files hold:
// every chunk of envs/sp_menu.pc and graphics/frontend/*.asr, every stored
// message of those files in full, and, in every container, each text string
// that names music, a theme or a sound file.
void menuMusicReport(const stdfs::path& root) {
    std::error_code ec;
    auto lower = [](std::string v) { return fs::toLower(std::move(v)); };
    std::size_t shown = 0;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto rel = stdfs::relative(path, root, ec).generic_string();
        const auto low = lower(rel);
        const bool menuFile = low.find("sp_menu") != std::string::npos || low.find("frontend/") != std::string::npos;
        if (menuFile) {
            print(std::format("{}: {} chunks\n", rel, a.chunks.size()));
            std::map<std::string, std::pair<std::size_t, std::size_t>> tags;
            for (const auto& c : a.chunks) {
                auto& t = tags[std::format("{} v{}", c.tagString(), c.version)];
                ++t.first;
                t.second += c.payload.size();
            }
            for (const auto& [t, n] : tags) print(std::format("  {}: {} chunks, {} bytes\n", t, n.first, n.second));
            for (const auto& c : a.chunks) {
                if (c.tagString() != "SMSG") continue;
                asura::StoredMessages sm;
                try { sm = asura::decodeSMSG(c); } catch (const std::exception& e) {
                    print(std::format("  SMSG: {}\n", e.what()));
                    continue;
                }
                for (std::size_t li = 0; li < sm.lists.size(); ++li)
                    for (const auto& m : sm.lists[li]) {
                        std::string hex;
                        for (const auto b : m.payload) hex += std::format(" {:02X}", static_cast<unsigned>(b));
                        print(std::format("  SMSG list {} id 0x{:04X} target {}:{}\n", li, m.id, m.target, hex));
                    }
            }
        }
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            if (tag == "EMOD" || tag == "NAV1" || tag == "HCAN" || tag == "HSKN" || tag == "SHAP") continue;
            std::string cur;
            auto flush = [&](std::size_t end) {
                if (cur.size() >= 4) {
                    const auto l = lower(cur);
                    if ((l.find("music") != std::string::npos || l.find("theme") != std::string::npos || l.find(".bik") != std::string::npos ||
                         l.find("tension") != std::string::npos || (menuFile && (l.find("sound") != std::string::npos || l.find(".wav") != std::string::npos))) &&
                        ++shown <= 400)
                        print(std::format("  string in {} {} v{} +{}: \"{}\"\n", rel, tag, c.version, end - cur.size(), cur.substr(0, 120)));
                }
                cur.clear();
            };
            for (std::size_t i = 0; i < c.payload.size(); ++i) {
                const auto ch = static_cast<unsigned char>(c.payload[i]);
                if (ch >= 0x20 && ch < 0x7F) cur.push_back(static_cast<char>(ch));
                else flush(i);
            }
            flush(c.payload.size());
        }
    });
    if (shown > 400) print(std::format("  ({} more strings not shown)\n", shown - 400));
}

// Stored messages (SMSG) decoded: every message id with its payload sizes,
// targets and examples, then every message carrying a music change (0x35,
// with or without bit 0x8000) in full.
// Music cues (ENTI 0x18, built at 0x447930): each decoded, and every
// stored message aimed at it (3 enable, 4 disable, 5 trigger, by the base
// entity's handler 0x446900), with the SMSG chunk and list that holds it.
// Which entity or cutscene sends that list is the next step.
void musicCueReport(const stdfs::path& root) {
    std::size_t cues = 0, aimed = 0;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        std::map<std::uint32_t, asura::Entity> found;
        for (const auto& c : a.chunks) {
            if (c.tagString() != "ENTI") continue;
            try {
                auto e = asura::decodeENTI(c.payload);
                if (e.type == asura::kMusicEntity) found[e.id] = e;
            } catch (const std::exception&) {}
        }
        if (found.empty()) return;
        std::map<std::uint32_t, std::vector<std::string>> messages;
        std::size_t smsg = 0;
        for (const auto& c : a.chunks) {
            if (c.tagString() != "SMSG") continue;
            try {
                const auto sm = asura::decodeSMSG(c);
                for (std::size_t li = 0; li < sm.lists.size(); ++li)
                    for (std::size_t k = 0; k < sm.lists[li].size(); ++k) {
                        const auto& m = sm.lists[li][k];
                        if (found.count(m.target))
                            messages[m.target].push_back(std::format("msg 0x{:X} in SMSG {} list {} (message {} of {})", m.id, smsg, li, k,
                                                                     sm.lists[li].size()));
                    }
            } catch (const std::exception&) {}
            ++smsg;
        }
        for (const auto& [id, e] : found) {
            ++cues;
            print(std::format("  {} id {}: {} track {} fade {:g} loop {} enabled {} (flags 0x{:X})\n", file, id,
                              e.musicCue ? "cue" : "UNDECODED", e.musicTrack, e.musicFade, e.musicLoop, e.musicEnabled, e.flags));
            for (const auto& m : messages[id]) { ++aimed; print("      " + m + "\n"); }
        }
    });
    print(std::format("{} music cues, {} stored messages aimed at them\n", cues, aimed));
}

// The HUD's files (graphics/HUD/hud.asr, hud2.asr): every chunk, the
// sprite atlases (TTXT: u32 count, padded texture name, then count x {f32
// u0, v0, u1, v1, sx, sy, padded sprite name}) and the textures' sizes.
void hudFileReport(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = fs::toLower(path.filename().string());
        // The HUD's atlases, and the menus' (menus.asr holds the menu sprites
        // such as bird-Arrow-left.tga that the pages name).
        const bool hud = file.rfind("hud", 0) == 0 && fs::toLower(path.parent_path().filename().string()) == "hud";
        const bool menus = file == "menus.asr" && fs::toLower(path.parent_path().filename().string()) == "frontend";
        if (!hud && !menus) return;
        print(std::format("--- {} ({} chunks)\n", path.filename().string(), a.chunks.size()));
        for (const auto& c : a.chunks) {
            const auto p = c.payload;
            print(std::format("  {} v{} [{} bytes] {}\n", c.tagString(), c.version, p.size(), c.hint()));
            if (c.tagString() != "TTXT" || p.size() < 8) continue;
            std::size_t at = 0;
            auto u32 = [&](std::size_t o) { std::uint32_t v = 0; std::memcpy(&v, p.data() + o, 4); return v; };
            auto str = [&]() {
                std::string out;
                std::size_t i = at;
                while (i < p.size() && p[i] != std::byte{0}) out += static_cast<char>(p[i++]);
                at = (i + 1 + 3) & ~std::size_t(3);
                return out;
            };
            const auto count = u32(0);
            at = 4;
            const auto tex = str();
            print(std::format("    texture {}, {} sprites\n", tex, count));
            for (std::uint32_t k = 0; k < count && at + 24 <= p.size(); ++k) {
                float v[6];
                std::memcpy(v, p.data() + at, 24);
                at += 24;
                const auto name = str();
                print(std::format("    {:<28} uv {:.4f} {:.4f} {:.4f} {:.4f}  size {:g} {:g}  ({:.1f} x {:.1f} px)\n", name, v[0], v[1], v[2], v[3], v[4],
                                  v[5], (v[2] - v[0]) * v[4], (v[3] - v[1]) * v[5]));
            }
        }
    });
}

// The level script as we read it (formats/asura/Logic.hpp): per file, the
// logic records decoded and failed by type, and what starts the script:
// timers enabled at load (duration, list C) and volumes enabled at load.
void levelScriptReport(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        std::map<std::uint16_t, std::pair<std::size_t, std::size_t>> byType; // decoded, failed
        std::vector<std::string> starts;
        std::size_t volumesOn = 0;
        for (const auto& c : a.chunks) {
            if (c.tagString() != "ENTI" || c.payload.size() < 8) continue;
            std::uint32_t tw = 0;
            std::memcpy(&tw, c.payload.data() + 4, 4);
            const auto t = static_cast<std::uint16_t>(tw & 0xFFFF);
            if (t != 1 && t != 11 && t != 13 && t != 14 && t != 0x14 && t != 0x1C) continue;
            const auto L = asura::decodeLogic(c.payload);
            auto& n = byType[t];
            if (!L) { ++n.second; continue; }
            ++n.first;
            if (L->type == asura::logic::kTimer && L->enabled && starts.size() < 12)
                starts.push_back(std::format("timer {} {:g}s list C {}", L->id, L->remaining, L->lists[2]));
            if (L->type == asura::logic::kVolume && L->enabled) ++volumesOn;
        }
        if (byType.empty()) return;
        std::string types;
        for (const auto& [t, n] : byType) types += std::format(" 0x{:X}:{}{}", t, n.first, n.second ? std::format("(+{} failed)", n.second) : std::string());
        print(std::format("  {}:{}; {} volumes on at load\n", path.filename().string(), types, volumesOn));
        for (const auto& st : starts) print("      " + st + "\n");
    });
}

// Runs our level script (game/Script) on each story level for 5 s with the
// player nowhere (no volume entered) and prints every message it delivers
// to something that is not a script entity, with the target's ENTI type
// and name. Then, for the first two story levels, every stored list with
// its messages and their targets' types: what the doors, characters and
// player are told.
// SP_00 and SP_01 in full: every logic record with its lists, who sends
// each stored list (logic records, relays, placed objects' event tables),
// and which volumes a body standing at each door and each character would
// be inside.
void levelScriptDump(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        const auto lower = fs::toLower(file);
        if (lower != "sp_00.pc" && lower != "sp_01.pc" && lower != "sp_menu.pc") return;
        std::vector<asura::LogicRecord> logic;
        std::vector<asura::Entity> placed;
        std::map<std::uint16_t, std::vector<std::string>> senders;
        for (const auto& c : a.chunks) {
            if (c.tagString() != "ENTI") continue;
            try {
                auto e = asura::decodeENTI(c.payload);
                for (const auto& [ev, list] : e.events) senders[list].push_back(std::format("0x{:X} {} event {}", e.type, e.id, ev));
                if (auto L = asura::decodeLogic(c.payload)) logic.push_back(*L);
                else if (e.placed) placed.push_back(std::move(e));
            } catch (const std::exception&) {}
        }
        static const char* kSlot[5] = {"A enable", "B disable", "C trigger", "D reset", "E trigger2"};
        print(std::format("  {}: {} logic records\n", file, logic.size()));
        for (const auto& L : logic) {
            std::string row = std::format("    0x{:X} {} {}", L.type, L.id, L.enabled ? "on " : "off");
            if (L.type == 1) row += std::format(" timer {:g}s", L.duration);
            if (L.type == 0xD) row += std::format(" counter {}", L.initial);
            if (L.type == 0x14)
                row += std::format(" box x {:.2f}..{:.2f} y {:.2f}..{:.2f} z {:.2f}..{:.2f} who 0x{:X} flags 0x{:X} entity {}", L.box[0], L.box[1], L.box[2],
                                   L.box[3], L.box[4], L.box[5], L.who, L.volumeFlags, L.volumeEntity);
            if (L.type == 0x1C) row += std::format(" value {} text \"{}\"", L.value, L.text);
            for (std::size_t i = 0; i < 5; ++i)
                if (L.lists[i] != 0xFFFF) {
                    row += std::format(" {}={}", kSlot[i], L.lists[i]);
                    senders[L.lists[i]].push_back(std::format("0x{:X} {} {}", L.type, L.id, kSlot[i]));
                }
            for (const auto& r : L.relay) {
                row += std::format(" relay {}{}", r.list, r.enabled ? "" : "(off)");
                senders[r.list].push_back(std::format("0x{:X} {} relay", L.type, L.id));
            }
            print(row + "\n");
        }
        print("    who sends each list:\n");
        for (const auto& [list, who] : senders) {
            std::string row = std::format("      list {}:", list);
            for (const auto& w : who) row += " [" + w + "]";
            print(row + "\n");
        }
        print("    volumes around doors and characters (data space, 1.5 units of slack):\n");
        for (const auto& e : placed) {
            if (e.type != 0x13 && e.type != 0x8001) continue;
            std::string row = std::format("      0x{:X} {} {} at ({:.2f} {:.2f} {:.2f}):", e.type, e.id, e.name, e.position[0], e.position[1], e.position[2]);
            for (const auto& L : logic) {
                if (L.type != 0x14) continue;
                bool in = true;
                for (std::size_t i = 0; i < 3; ++i) in &= e.position[i] >= L.box[i * 2] - 1.5f && e.position[i] <= L.box[i * 2 + 1] + 1.5f;
                if (in) row += std::format(" {}{}", L.id, L.enabled ? "" : "(off)");
            }
            print(row + "\n");
        }
    });
}

void scriptRunReport(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        const auto lower = fs::toLower(file);
        if (lower.rfind("sp_", 0) != 0 && lower.rfind("ar_01", 0) != 0) return;
        if (lower.find(".dsg") != std::string::npos) return;
        game::Script sc;
        sc.setRanges({0, 29999}, {30000, 59999});
        std::map<std::uint32_t, std::pair<std::uint16_t, std::string>> types;
        std::vector<asura::StoredMessages> stores;
        for (const auto& c : a.chunks) {
            if (c.tagString() == "SMSG") {
                try { stores.push_back(asura::decodeSMSG(c)); sc.setStore(stores.back()); } catch (const std::exception&) {}
            }
            if (c.tagString() != "ENTI") continue;
            try {
                const auto e = asura::decodeENTI(c.payload);
                types[e.id] = {e.type, e.name};
                if (e.musicCue) sc.add(std::make_unique<game::MusicCue>(e.id, e.musicEnabled, e.musicTrack, e.musicFade, e.musicLoop));
                if (auto L = asura::decodeLogic(c.payload))
                    if (auto le = game::makeLogicEntity(*L)) sc.add(std::move(le));
            } catch (const std::exception&) {}
        }
        auto describe = [&](const game::ScriptMessage& m) {
            std::string hex;
            for (const auto b : m.payload) hex += std::format(" {:02X}", static_cast<unsigned>(b));
            const auto it = types.find(m.target);
            const auto what = it == types.end() ? std::string(m.target < 12 ? "(routing mode)" : m.target == 1000 ? "(player 1)" : "(no entity)")
                                                : std::format("(type 0x{:X}{})", it->second.first, it->second.second.empty() ? "" : " " + it->second.second);
            return std::format("msg 0x{:X} -> {} {} from {}{}", m.type, m.target, what, m.sender, hex);
        };
        std::vector<std::string> lines;
        float t = 0;
        sc.other = [&](const game::ScriptMessage& m) {
            if (lines.size() < 40) lines.push_back(std::format("{:5.2f}s {}", t, describe(m)));
        };
        for (int i = 0; i < 300; ++i, t += 1.0f / 60) sc.step(1.0f / 60);
        print(std::format("  {}: {} messages delivered in 5 s; to non-script targets:\n", file, sc.delivered()));
        for (const auto& l : lines) print("      " + l + "\n");
        if (lower.rfind("sp_00", 0) != 0 && lower.rfind("sp_01", 0) != 0 && lower != "sp_menu.pc") return;
        for (const auto& sm : stores) {
            print(std::format("    store {} ({} lists):\n", sm.flag, sm.lists.size()));
            for (std::size_t li = 0; li < sm.lists.size(); ++li) {
                if (sm.lists[li].empty()) continue;
                std::string row;
                for (const auto& m : sm.lists[li]) row += " | " + describe({m.id, m.target, 0, m.payload});
                print(std::format("      list {}:{}\n", li + (sm.flag ? 30000 : 0), row));
            }
        }
    });
}

// The menu level's cutscenes, word for word: SP_Menu draws its judges and
// scientists through cutscenes (7 ENTI type 3 triggers; clips such as
// psi_judge_clipboard_fidget), and SP_02End shares its clips. Every CUTS,
// CTAC, CTAT, CTEV, CTTR and CRNA chunk of those two levels, and their type 3
// and 0xA entities, so the cutscene decoder can be checked against them.
void cutsceneDump(const stdfs::path& root) {
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        if (file != "SP_Menu.pc" && file != "SP_02End.pc") return;
        // The multi-part models (props drawn part i at bone i) and the
        // skeletons in the file, to check parts against bones.
        std::vector<asura::Skeleton> skeletons;
        for (const auto& c : a.chunks)
            if (c.tagString() == "HSKN") try { skeletons.push_back(asura::decodeHSKN(c.version, c.payload)); } catch (const std::exception&) {}
        const asura::Chunk* lastText = nullptr;
        const asura::Chunk* lastMtrl = nullptr;
        const asura::Chunk* textOfMtrl = nullptr;
        for (const auto& c : a.chunks) {
            // File order: each MTRL replaces the material table and each
            // TEXT the texture table, as the original loads them.
            if (c.tagString() == "TEXT") lastText = &c;
            if (c.tagString() == "MTRL") { lastMtrl = &c; textOfMtrl = lastText; }
            if (c.tagString() != "RSCF") continue;
            const auto res = asura::parseResource(c);
            if (!res.resource || res.resource->type != 0 || res.resource->unknown != asura::kMeshIdMulti) continue;
            {
                std::vector<std::string> names;
                std::vector<asura::Material> mats;
                const auto* t = lastMtrl ? textOfMtrl : lastText;
                try { if (t) names = asura::decodeTEXT(*t).names; } catch (const std::exception&) {}
                try { if (lastMtrl) mats = asura::decodeMTRL(*lastMtrl).entries; } catch (const std::exception&) {}
                std::string row = std::format("{} multi-part model '{}' materials: MTRL {} entries, TEXT {} names:", file, res.resource->name,
                                              lastMtrl ? std::to_string(mats.size()) : std::string("none"), names.size());
                for (std::size_t k = 0; k < mats.size() && k < 8; ++k)
                    row += std::format(" [{}: slot {} flags 0x{:X} {}]", k, mats[k].slot, mats[k].flags, mats[k].slot < names.size() ? names[mats[k].slot] : "-");
                if (mats.empty())
                    for (std::size_t k = 0; k < names.size() && k < 8; ++k) row += " " + names[k];
                print(row + "\n");
            }
            try {
                const auto m = asura::decodeMesh(asura::kMeshIdMulti, res.resource->data);
                std::string line = std::format("{} multi-part model '{}' ({}): {} parts, {} vertices, {} triangles;", file, res.resource->name, m.name, m.parts.size(),
                                               m.vertices.size(), m.triangles().size());
                for (std::size_t i = 0; i < m.parts.size(); ++i)
                    line += std::format(" [{}: material {} vertices {}+{} tris {}]", i, m.parts[i].material, m.parts[i].vertexStart, m.parts[i].vertexCount,
                                        m.partTriangles(i).size());
                std::string sk = " skeleton: none named so";
                for (const auto& k : skeletons)
                    if (fs::toLower(k.name) == fs::toLower(m.name)) sk = std::format(" skeleton '{}' {} bones", k.name, k.bones.size());
                print(line + sk + "\n");
            } catch (const std::exception& ex) {
                print(std::format("{} multi-part model '{}': {}\n", file, res.resource->name, ex.what()));
            }
        }
        for (const auto& k : skeletons) print(std::format("{} skeleton '{}': {} bones\n", file, k.name, k.bones.size()));
        // Its lights (LITE), decoded as the engine does, with the raw words.
        for (const auto& c : a.chunks) {
            if (c.tagString() != "LITE") continue;
            try {
                const auto lite = asura::decodeLITE(c.version, c.payload);
                print(std::format("{} LITE v{}: {} lights, colour A {:g} {:g} {:g}, colour B {:g} {:g} {:g}, flag {}\n", file, c.version, lite.lights.size(),
                                  lite.colourA[0], lite.colourA[1], lite.colourA[2], lite.colourB[0], lite.colourB[1], lite.colourB[2], lite.flag));
                for (const auto& l : lite.lights) {
                    std::string row = std::format("    at {:.2f} {:.2f} {:.2f} dir {:.2f} {:.2f} {:.2f} rgb {:g} {:g} {:g} x{:g} radius {:g} flags 0x{:X}{} |", l.position[0],
                                                  l.position[1], l.position[2], l.direction[0], l.direction[1], l.direction[2], l.rgb[0], l.rgb[1], l.rgb[2],
                                                  l.intensity, l.radius, l.flags, (l.flags & 4) ? " (lights models)" : "");
                    for (std::size_t w = 11; w < l.raw.size(); ++w) row += std::format(" {:08X}", l.raw[w]);
                    print(row + "\n");
                }
            } catch (const std::exception& ex) {
                print(std::format("{} LITE v{}: {}\n", file, c.version, ex.what()));
            }
        }
        // Decoded as the engine does (asura/Cutscene), then the raw words.
        std::vector<asura::CutsceneChunk> cs;
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            if (tag == "CUTS" || tag == "CTAC" || tag == "CTTR" || tag == "CTAT" || tag == "CTEV") cs.push_back({tag, c.version, c.unknown, c.payload});
        }
        std::size_t errors = 0;
        for (const auto& sc : asura::decodeCutscenes(cs, &errors)) {
            print(std::format("{} cutscene '{}': length {:g} flags 0x{:X} fov {:g} folder '{}' audio '{}', {} actors, {} events\n", file, sc.name, sc.length,
                              sc.flags, sc.fov, sc.folder, sc.audio, sc.actors.size(), sc.events.size()));
            for (const auto& ac : sc.actors) {
                std::string line = std::format("    actor '{}' type {} id {} char {} anim {} animFlags 0x{:X} tracks {}", ac.name, ac.type, ac.objectId,
                                               ac.charIndex >= 0 && static_cast<std::size_t>(ac.charIndex) < sc.charNames.size() ? sc.charNames[static_cast<std::size_t>(ac.charIndex)] : "-",
                                               ac.animIndex >= 0 && static_cast<std::size_t>(ac.animIndex) < sc.animNames.size() ? sc.animNames[static_cast<std::size_t>(ac.animIndex)] : "-",
                                               ac.animFlags, ac.tracks.size());
                for (const auto& t : ac.tracks)
                    line += std::format(" [{} keys {:g}..{:g}s flags 0x{:X} first ({:.2f} {:.2f} {:.2f})]", t.positions.size(), t.times.front(), t.times.back(), t.flags,
                                        t.positions[0][0], t.positions[0][1], t.positions[0][2]);
                print(line + "\n");
            }
            for (const auto& ev : sc.events) print(std::format("    event type {} at {:g}s actor '{}' anim {} value {}\n", ev.type, ev.time, ev.actor, ev.animIndex, ev.value));
        }
        print(std::format("{}: {} cutscene chunks, {} failed to decode\n", file, cs.size(), errors));
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            bool want = tag == "CUTS" || tag == "CTAC" || tag == "CTAT" || tag == "CTEV" || tag == "CTTR" || tag == "CRNA";
            if (tag == "ENTI" && c.payload.size() >= 8) {
                std::uint32_t t;
                std::memcpy(&t, c.payload.data() + 4, 4);
                want = (t & 0xFFFF) == 3 || (t & 0xFFFF) == 0xA;
                if ((t & 0xFFFF) == 3) {
                    const auto e = asura::decodeENTI(c.payload);
                    print(std::format("{} cutscene trigger {}: '{}' flags 0x{:X}{}\n", file, e.id, e.cutsceneName, e.cutsceneFlags, e.cutsceneTrigger ? "" : " (not decoded)"));
                }
            }
            if (!want) continue;
            std::string line = std::format("{} {} v{} [{}]:", file, tag, c.version, c.payload.size());
            for (std::size_t k = 0; k + 4 <= c.payload.size() && k < 4096; k += 4) {
                std::uint32_t v;
                std::memcpy(&v, c.payload.data() + k, 4);
                line += std::format("{}{:08X}", k % 32 ? " " : std::format("\n    +{:4}:", k), v);
            }
            // The text, to spot names.
            std::string txt;
            for (const auto b : c.payload) {
                const auto ch = static_cast<unsigned char>(b);
                txt += (ch >= 32 && ch < 127) ? static_cast<char>(ch) : '.';
                if (txt.size() >= 4096) break;
            }
            print(line + "\n    text: " + txt + "\n");
        }
    });
}

void storedMessageReport(const stdfs::path& root) {
    struct Seen {
        std::size_t count = 0;
        std::set<std::size_t> sizes;
        std::map<std::uint32_t, std::size_t> targets;
        std::vector<std::string> examples;
    };
    std::map<std::uint16_t, Seen> ids;
    std::size_t chunks = 0, failed = 0, lists = 0, flagged = 0;
    std::vector<std::string> music;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        const auto file = path.filename().string();
        for (const auto& c : a.chunks) {
            if (c.tagString() != "SMSG") continue;
            ++chunks;
            asura::StoredMessages sm;
            try { sm = asura::decodeSMSG(c); } catch (const std::exception& e) {
                ++failed;
                print(std::format("  {}: {}\n", file, e.what()));
                continue;
            }
            lists += sm.lists.size();
            flagged += sm.flag ? 1 : 0;
            for (std::size_t li = 0; li < sm.lists.size(); ++li)
                for (const auto& m : sm.lists[li]) {
                    auto& s = ids[m.id];
                    ++s.count;
                    s.sizes.insert(m.payload.size());
                    ++s.targets[m.target];
                    std::string hex;
                    for (const auto b : m.payload) hex += std::format(" {:02X}", static_cast<unsigned>(b));
                    const auto line = std::format("{} list {} target {}:{}", file, li, m.target, hex);
                    if (s.examples.size() < 4) s.examples.push_back(line);
                    if ((m.id & 0x7FFF) == 0x35) music.push_back(line);
                }
        }
    });
    print(std::format("{} SMSG chunks ({} with flag 1), {} failed, {} lists\n", chunks, flagged, failed, lists));
    for (const auto& [id, s] : ids) {
        std::string sizes, targets;
        for (const auto z : s.sizes) sizes += std::format(" {}", z);
        std::size_t shown = 0;
        for (const auto& [t, n] : s.targets)
            if (shown++ < 8) targets += std::format(" {}x{}", t, n);
        print(std::format("  id 0x{:04X}: {} messages, payload sizes{}, targets{}{}\n", id, s.count, sizes, targets,
                          s.targets.size() > 8 ? std::format(" (+{} more)", s.targets.size() - 8) : std::string()));
        for (const auto& e : s.examples) print("      " + e + "\n");
    }
    print(std::format("music messages (id 0x35 or 0x8035): {}\n", music.size()));
    for (const auto& m : music) print("  " + m + "\n");
}

// Movers (ENTI 0x13, doors and lifts): path, speed, flags, sound ids, and
// the bounds of the mesh the tail hash names, to see whether door meshes are
// stored about their own origin or where they stand in the level.
void moverReport(const stdfs::path& root) {
    std::map<std::uint32_t, std::pair<std::array<float, 3>, std::array<float, 3>>> bounds;
    std::vector<std::pair<std::string, asura::Entity>> movers;
    std::vector<std::string> moverWords;
    forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
        for (const auto& c : a.chunks) {
            const auto tag = c.tagString();
            try {
                if (tag == "RSCF") {
                    auto res = asura::parseResource(c);
                    if (!res.resource || res.resource->type != 0 || res.resource->unknown != asura::kMeshIdRigid) continue;
                    const auto m = asura::decodeMesh(res.resource->unknown, res.resource->data);
                    std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
                    for (const auto& v : m.vertices)
                        for (std::size_t i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], v.pos[i]); hi[i] = std::max(hi[i], v.pos[i]); }
                    bounds.emplace(m.nameHash, std::make_pair(lo, hi));
                } else if (tag == "ENTI" && c.payload.size() >= 8) {
                    auto e = asura::decodeENTI(c.payload);
                    if (e.type == asura::kMoverEntity) {
                        // Every word of SP_00's movers, to read the words between
                        // the portal list and the placement (the door's object
                        // flags: bit 0 lets the player use it).
                        if (path.filename().string() == "SP_00.pc") {
                            std::string w = std::format("  SP_00 mover {} words:", e.id);
                            for (std::size_t k = 0; k + 4 <= c.payload.size() && k < e.placementOffset + 160; k += 4) {
                                std::uint32_t v;
                                std::memcpy(&v, c.payload.data() + k, 4);
                                w += std::format("{}{:08X}", k % 64 ? " " : std::format("\n    +{:3}:", k), v);
                            }
                            moverWords.push_back(w + "\n");
                        }
                        movers.emplace_back(path.filename().string(), std::move(e));
                    }
                }
            } catch (const std::exception&) {}
        }
    });
    int decoded = 0, local = 0, inLevel = 0, noMesh = 0;
    for (const auto& [file, e] : movers) {
        decoded += e.mover ? 1 : 0;
        std::string line = std::format("  {:<12} id {:6} at ({:.2f} {:.2f} {:.2f}) rot ({:.3f} {:.3f} {:.3f} {:.3f}) placement +{}", file, e.id,
                                       e.position[0], e.position[1], e.position[2], e.rotation[0], e.rotation[1], e.rotation[2],
                                       e.rotation[3], e.placementOffset);
        if (e.mover)
            line += std::format(" path ({:.2f} {:.2f} {:.2f}) -> ({:.2f} {:.2f} {:.2f}) time {:g} flags 0x{:X} sounds {} {} {} {} {} {} {} {} {} linked {} portals {} events {} value 0x{:08X} object flags 0x{:X}{}",
                                e.moverStart[0], e.moverStart[1], e.moverStart[2], e.moverEnd[0], e.moverEnd[1], e.moverEnd[2], e.moverTime,
                                e.moverFlags, e.moverSounds[0], e.moverSounds[1], e.moverSounds[2], e.moverSounds[3], e.moverSounds[4],
                                e.moverSounds[5], e.moverSounds[6], e.moverSounds[7], e.moverSounds[8], e.moverLinked.size(),
                                e.moverPortals.size(), e.events.size(), std::bit_cast<std::uint32_t>(e.placementValue), e.objectFlags,
                                e.usable ? " usable" : "");
        else
            line += " (no mover header)";
        if (auto it = bounds.find(e.modelHash); it != bounds.end()) {
            const auto& [lo, hi] = it->second;
            float mid2 = 0, gap2 = 0;
            for (std::size_t i = 0; i < 3; ++i) {
                const float mid = (lo[i] + hi[i]) * 0.5f;
                mid2 += mid * mid;
                gap2 += (mid - e.position[i]) * (mid - e.position[i]);
            }
            const bool level = mid2 > 4.0f && gap2 < mid2 * 0.25f;
            (level ? inLevel : local) += 1;
            line += std::format(" mesh 0x{:08X} ({:.2f} {:.2f} {:.2f})..({:.2f} {:.2f} {:.2f}) {}", e.modelHash, lo[0], lo[1], lo[2], hi[0], hi[1],
                                hi[2], level ? "LEVEL-SPACE" : "local");
        } else {
            ++noMesh;
            line += std::format(" mesh 0x{:08X} not found", e.modelHash);
        }
        print(line + "\n");
    }
    print(std::format("{} movers, {} with the mover header; meshes: {} local, {} in level space, {} not found\n", movers.size(), decoded, local,
                      inLevel, noMesh));
    for (const auto& w : moverWords) print(w);
}

// What the game view draws for door, lift and prop meshes: the mesh copy it
// picks, the TEXT list before it, the texture that list names, and that
// texture's alpha (a texture judged a cut-out has its clear pixels dropped).
void placedMeshTextureReport(const stdfs::path& root) {
    asura::ResourceIndex index;
    index.build(root);
    std::map<std::uint32_t, std::vector<const asura::ResourceEntry*>> byHash;
    for (const auto& e : index.chunks()) {
        if (e.chunkTag != "RIGD" || e.dataSize < 4) continue;
        if (auto d = asura::ResourceIndex::readData(e); d && d->size() >= 4) {
            std::uint32_t h = 0;
            std::memcpy(&h, d->data(), 4);
            byHash[h].push_back(&e);
        }
    }
    for (const char* level : {"SP_00.pc", "SP_01.pc"}) {
        std::set<std::uint32_t> done;
        int props = 0;
        forEachContainer(root, [&](const stdfs::path& path, const asura::Archive& a) {
            if (fs::toLower(path.filename().string()) != fs::toLower(level)) return;
            for (const auto& c : a.chunks) {
                if (c.tagString() != "ENTI" || c.payload.size() < 8) continue;
                asura::Entity e;
                try { e = asura::decodeENTI(c.payload); } catch (const std::exception&) { continue; }
                if (!e.placed || e.modelHash == 0 || e.type == 0x8001) continue;
                const bool sp00 = fs::toLower(level) == "sp_00.pc";
                if (!sp00 && e.type == 7 && ++props > 6) continue;
                const bool first = done.insert(e.modelHash).second;
                if (!first && !sp00) continue;
                std::string line = std::format("  {} type 0x{:X} id {} mesh 0x{:08X} at ({:.2f} {:.2f} {:.2f}):", level, e.type, e.id, e.modelHash,
                                               e.position[0], e.position[1], e.position[2]);
                const auto it = byHash.find(e.modelHash);
                if (it == byHash.end()) { print(line + " no mesh\n"); continue; }
                const asura::ResourceEntry* m = it->second.front();
                for (const auto* x : it->second)
                    if (fs::toLower(x->container.filename().string()) == fs::toLower(level)) m = x;
                line += std::format(" from {} ({} copies)", m->container.filename().string(), it->second.size());
                try {
                    auto d = asura::ResourceIndex::readData(*m);
                    const auto mesh = asura::decodeMesh(2, *d);
                    const auto tris = mesh.triangles();
                    std::size_t bad = 0;
                    for (const auto& t : tris) bad += (t[0] >= mesh.vertices.size() || t[1] >= mesh.vertices.size() || t[2] >= mesh.vertices.size()) ? 1 : 0;
                    line += std::format(" {} verts {} tris ({} out of range) flags 0x{:X}", mesh.vertices.size(), tris.size(), bad, mesh.flags);
                    // Bounds and the game view's guess (LevelPlay.cpp spawnProps):
                    // a mesh whose middle lies near its placement is taken
                    // as stored in level space.
                    std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
                    for (const auto& v : mesh.vertices)
                        for (int i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], v.pos[i]); hi[i] = std::max(hi[i], v.pos[i]); }
                    float mid2 = 0, gap2 = 0;
                    for (int i = 0; i < 3; ++i) {
                        const float mid = (lo[i] + hi[i]) * 0.5f;
                        mid2 += mid * mid;
                        gap2 += (mid - e.position[i]) * (mid - e.position[i]);
                    }
                    line += std::format(" bounds ({:.2f} {:.2f} {:.2f})..({:.2f} {:.2f} {:.2f}) -> {}", lo[0], lo[1], lo[2], hi[0], hi[1], hi[2],
                                        mid2 > 4.0f && gap2 < mid2 * 0.25f ? "level space" : "about its placement");
                } catch (const std::exception& ex) { line += std::format(" DECODE FAILED {}", ex.what()); }
                if (!first) { print(line + "\n"); continue; }
                // The texture as the original picks it (0x483BF0): the
                // header's fourth word is a material of the last MTRL before
                // the mesh, whose slot is a name of the last TEXT before
                // that MTRL.
                std::uint32_t material = 0;
                try { material = asura::decodeMesh(m->id, *asura::ResourceIndex::readData(*m)).flags; } catch (const std::exception&) {}
                const asura::ResourceEntry* mtrl = nullptr;
                for (const auto* t : index.chunksIn(m->container, "MTRL"))
                    if (t->dataOffset < m->dataOffset && (!mtrl || t->dataOffset > mtrl->dataOffset)) mtrl = t;
                const asura::ResourceEntry* text = nullptr;
                for (const auto* t : index.chunksIn(m->container, "TEXT"))
                    if (t->dataOffset < (mtrl ? mtrl->dataOffset : m->dataOffset) && (!text || t->dataOffset > text->dataOffset)) text = t;
                if (!text) { print(line + " no TEXT before it\n"); continue; }
                std::vector<std::string> names;
                try {
                    asura::Chunk tc;
                    tc.tag = {'T', 'E', 'X', 'T'};
                    tc.version = text->chunkVersion;
                    tc.payload = *asura::ResourceIndex::readData(*text);
                    names = asura::decodeTEXT(tc).names;
                } catch (const std::exception&) {}
                std::uint32_t slot = material;
                line += std::format(" material {}", material);
                if (mtrl) {
                    std::vector<asura::Material> mats;
                    try {
                        asura::Chunk mc;
                        mc.tag = {'M', 'T', 'R', 'L'};
                        mc.version = mtrl->chunkVersion;
                        mc.payload = *asura::ResourceIndex::readData(*mtrl);
                        mats = asura::decodeMTRL(mc).entries;
                    } catch (const std::exception&) {}
                    line += std::format(" of MTRL {}", mats.size());
                    if (material >= mats.size()) { print(line + " (out of range)\n"); continue; }
                    slot = mats[material].slot;
                    line += std::format(" -> slot {} flags 0x{:X}", slot, mats[material].flags);
                }
                line += std::format(" of TEXT {}", names.size());
                if (slot >= names.size()) { print(line + " (out of range)\n"); continue; }
                line += " " + names[slot];
                const auto* te = index.find(names[slot]);
                if (!te) { print(line + " texture not found\n"); continue; }
                try {
                    const auto img = image::decodeAuto(*asura::ResourceIndex::readData(*te));
                    std::size_t n = std::size_t{img.width} * img.height, clear = 0, between = 0;
                    for (std::size_t i = 0; i < n && i * 4 + 3 < img.rgba.size(); ++i) {
                        const auto al = img.rgba[i * 4 + 3];
                        if (al < 32) ++clear;
                        else if (al < 224) ++between;
                    }
                    const bool cutout = n > 0 && clear * 50 >= n && between * 10 < clear;
                    line += std::format(" | {}x{} alpha: {} clear {} between {} opaque -> {}", img.width, img.height, clear, between,
                                        n - clear - between, cutout ? (clear * 20 >= n * 19 ? "cut-out, ALL CLEAR" : "cut-out") : "solid");
                } catch (const std::exception& ex) { line += std::format(" | texture decode failed: {}", ex.what()); }
                print(line + "\n");
            }
        });
    }
}

// The challenge and arrest: Dredd's shouts and the rap sheet (docs/GAMEPLAY.md).
// From Dredd.exe: the per-speaker voice table (0x5F3CF8, i32 per speaker
// type), the per-category offset table (0x5F3E30, i8 per category) and the
// one after it (0x5F3E48); a speech id is 10000 + voice x 29 + offset
// (FUN_0051E150). Then the crime table (0x6174A0, 50 records of 0x14
// bytes: text id, sentence in months, ...), and the speech files each
// voice has for category 0 (the challenge) and 8..17 (the arrest, by
// sentence). Last, the gloss lookup's pixels.
void arrestReport(const stdfs::path& root) {
    asura::StringTable text;
    if (auto p = fs::resolveCaseInsensitive(root, "Misc/English.asr"))
        if (auto d = fs::readFile(*p))
            for (const auto& c : asura::load(*d).chunks)
                if (c.tagString() == "LTXT") text = asura::decodeLTXT(c);
    stdfs::path game;
    std::uintmax_t best = 0;
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec) || fs::toLower(it->path().extension().string()) != ".exe") continue;
        if (it->file_size(ec) > best) { best = it->file_size(ec); game = it->path(); }
    }
    asura::ResourceIndex index;
    index.build(root);
    asura::SoundBank bank;
    bank.build(index);
    auto speechName = [&](std::uint32_t id) -> std::string {
        if (const auto* e = bank.speech(id)) return e->name.empty() ? std::string("(unnamed)") : e->name;
        return "-";
    };
    std::vector<std::int32_t> voices;
    std::vector<std::int8_t> offsets;
    if (game.empty()) print("no .exe found\n");
    else if (auto raw = fs::readFile(game); raw && raw->size() > 0x40 && pe::u32(*raw, pe::u32(*raw, 0x3C)) == 0x00004550) {
        const auto& b = *raw;
        const std::size_t coff = pe::u32(b, 0x3C) + 4, opt = coff + 20;
        const std::uint32_t imageBase = pe::u32(b, opt + 28);
        struct Sec { std::uint32_t va, raw, rawSize; };
        std::vector<Sec> secs;
        for (std::size_t i = 0, st = opt + pe::u16(b, coff + 16); i < pe::u16(b, coff + 2); ++i)
            secs.push_back({pe::u32(b, st + i * 40 + 12), pe::u32(b, st + i * 40 + 20), pe::u32(b, st + i * 40 + 16)});
        auto off = [&](std::uint32_t va, std::size_t n) -> std::optional<std::size_t> {
            for (const auto& sc : secs)
                if (va - imageBase >= sc.va && va - imageBase < sc.va + sc.rawSize) {
                    const std::size_t o = va - imageBase - sc.va + sc.raw;
                    if (o + n <= b.size()) return o;
                }
            return std::nullopt;
        };
        print("=== voice per speaker type (0x5F3CF8, i32; types FUN_0051D210 accepts) ===\n");
        std::string line;
        for (std::uint32_t t = 0; t < 0x49; ++t) {
            const auto o = off(0x5F3CF8 + t * 4, 4);
            const auto v = o ? static_cast<std::int32_t>(pe::u32(b, *o)) : -1;
            voices.push_back(v);
            line += std::format(" {}:{}", t, v);
        }
        print(line + "\n=== offset per speech category (0x5F3E30, i8) ===\n");
        line.clear();
        for (std::uint32_t c = 0; c < 0x18; ++c) {
            const auto o = off(0x5F3E30 + c, 1);
            const auto v = o ? static_cast<std::int8_t>(b[*o]) : std::int8_t{-1};
            offsets.push_back(v);
            line += std::format(" {}:{}", c, v);
        }
        print(line + "\n=== per category (0x5F3E48, i32) ===\n");
        line.clear();
        for (std::uint32_t c = 0; c < 0x12; ++c)
            if (const auto o = off(0x5F3E48 + c * 4, 4)) line += std::format(" {}:{}", c, static_cast<std::int32_t>(pe::u32(b, *o)));
        print(line + "\n=== crime table (0x6174A0, 50 x 0x14: text id, months, three more words) ===\n");
        for (std::uint32_t i = 0; i < 50; ++i) {
            const auto o = off(0x6174A0 + i * 0x14, 0x14);
            if (!o) { print(std::format("  {:2} (not in the file)\n", i)); continue; }
            const auto id = pe::u32(b, *o), months = pe::u32(b, *o + 4);
            print(std::format("  {:2} text {} months {} | 0x{:X} 0x{:X} 0x{:X} | {}\n", i, id, months, pe::u32(b, *o + 8), pe::u32(b, *o + 12),
                              pe::u32(b, *o + 16), id < text.strings.size() ? text.get(id) : std::string("-")));
        }
    }
    // Every distinct voice: its challenge line (category 0) and its arrest
    // lines by sentence (categories 8..17).
    std::vector<std::int32_t> distinct;
    for (const auto v : voices)
        if (v >= 0 && v < 400 && std::find(distinct.begin(), distinct.end(), v) == distinct.end()) distinct.push_back(v);
    std::sort(distinct.begin(), distinct.end());
    print("=== speech files by voice and category (id = 10000 + voice x 29 + offset) ===\n");
    for (const auto v : distinct) {
        std::string types;
        for (std::size_t t = 0; t < voices.size(); ++t)
            if (voices[t] == v) types += std::format(" {}", t);
        print(std::format("  voice {} (speaker types{}):\n", v, types));
        for (std::size_t c = 0; c < offsets.size() && c < 0x12; ++c) {
            const auto id = static_cast<std::uint32_t>(10000 + v * 29 + offsets[c]);
            print(std::format("    cat {:2} id {} {}\n", c, id, speechName(id)));
        }
    }
    // Every speech id whose file is Dredd's (any range): the player's
    // shouts are not in the AI voices' range (report 97600675: none there).
    std::vector<std::pair<std::uint32_t, std::string>> dreddLines;
    for (const auto& [id, e] : bank.speechEntries())
        if (fs::toLower(e.name).find("judge_dredd") != std::string::npos) dreddLines.emplace_back(id, e.name);
    std::sort(dreddLines.begin(), dreddLines.end());
    for (const auto& [id, n] : dreddLines)
        print(std::format("  dredd speech {}{}: {}\n", id, id >= 10000 && id < 11400 ? std::format(" (voice {}, slot {})", (id - 10000) / 29, (id - 10000) % 29) : std::string(), n));
    print(std::format("{} speech ids name a judge_dredd file\n", dreddLines.size()));
    // And every indexed resource under a judge_dredd speech folder (type 3
    // sounds included), with its sound id when it has one.
    std::size_t files = 0;
    for (const auto& e : index.entries()) {
        const auto n = fs::toLower(e.name);
        if (n.find("spch_en") == std::string::npos || n.find("judge_dredd") == std::string::npos) continue;
        print(std::format("  dredd file {} ({} id {}, speech id {})\n", e.name, e.container.filename().string(), e.id, bank.speechIdOf(e)));
        ++files;
    }
    print(std::format("{} indexed files in Dredd's speech folders\n", files));
    // The gloss lookup the character shader was taken to use (now off).
    for (const auto& e : index.entries()) {
        if (!e.isTexture() || fs::toLower(e.name).find("specularshader4") == std::string::npos) continue;
        auto d = asura::ResourceIndex::readData(e);
        if (!d) continue;
        try {
            const auto img = image::decodeAuto(*d);
            print(std::format("=== {} {}x{} {}: rows of r,g,b,a ===\n", e.name, img.width, img.height, img.sourceFormat));
            for (std::uint32_t y = 0; y < img.height && y < 16; ++y) {
                std::string row = "  ";
                for (std::uint32_t x = 0; x < img.width && x < 16; ++x) {
                    const std::size_t o = (static_cast<std::size_t>(y) * img.width + x) * 4;
                    row += std::format("{:02X}{:02X}{:02X}{:02X} ", img.rgba[o], img.rgba[o + 1], img.rgba[o + 2], img.rgba[o + 3]);
                }
                print(row + "\n");
            }
        } catch (const std::exception& ex) {
            print(std::string("gloss lookup: ") + ex.what() + "\n");
        }
    }
}

void frontendReport(const stdfs::path& root) {
    asura::StringTable text;
    if (auto p = fs::resolveCaseInsensitive(root, "Misc/English.asr")) {
        if (auto d = fs::readFile(*p)) {
            const auto a = asura::load(*d);
            for (const auto& c : a.chunks)
                if (c.tagString() == "LTXT") text = asura::decodeLTXT(c);
        }
    }
    print(std::format("=== Misc/English.asr: {} strings ===\n", text.strings.size()));
    for (std::size_t i = 0; i < text.strings.size(); ++i) {
        std::string s = text.strings[i];
        for (auto& ch : s)
            if (ch == '\n' || ch == '\r') ch = '|';
        if (s.size() > 160) s = s.substr(0, 160) + "...";
        print(std::format("  {:4} 0x{:03X} {}\n", i, i, s));
    }
    auto label = [&](std::uint32_t id) { return id < text.strings.size() ? "\"" + text.get(id) + "\"" : std::string("-"); };

    // The game executable (the biggest .exe), its sections parsed quietly.
    stdfs::path game;
    std::uintmax_t best = 0;
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec) || fs::toLower(it->path().extension().string()) != ".exe") continue;
        if (it->file_size(ec) > best) { best = it->file_size(ec); game = it->path(); }
    }
    if (game.empty()) { print("no .exe found\n"); return; }
    auto raw = fs::readFile(game);
    if (!raw) return;
    const auto& b = *raw;
    if (b.size() < 0x40 || pe::u32(b, pe::u32(b, 0x3C)) != 0x00004550) { print("not a PE file\n"); return; }
    const std::size_t coff = pe::u32(b, 0x3C) + 4, opt = coff + 20;
    const std::uint32_t imageBase = pe::u32(b, opt + 28);
    struct Sec { std::uint32_t va, vsize, raw, rawSize; };
    std::vector<Sec> secs;
    for (std::size_t i = 0, st = opt + pe::u16(b, coff + 16); i < pe::u16(b, coff + 2); ++i)
        secs.push_back({pe::u32(b, st + i * 40 + 12), pe::u32(b, st + i * 40 + 8), pe::u32(b, st + i * 40 + 20), pe::u32(b, st + i * 40 + 16)});
    auto off = [&](std::uint32_t va) -> std::optional<std::size_t> {
        for (const auto& s : secs)
            if (va - imageBase >= s.va && va - imageBase < s.va + s.rawSize) {
                const std::size_t o = va - imageBase - s.va + s.raw;
                if (o + 4 <= b.size()) return o;
            }
        return std::nullopt;
    };
    auto w = [&](std::uint32_t va) -> std::optional<std::uint32_t> {
        if (auto o = off(va)) return pe::u32(b, *o);
        return std::nullopt;
    };
    auto f32 = [&](std::uint32_t va) {
        float f = 0;
        if (auto v = w(va)) std::memcpy(&f, &*v, 4);
        return f;
    };
    auto str = [&](std::uint32_t va) -> std::string {
        if (auto o = off(va)) return pe::cstr(b, *o, 120);
        return {};
    };
    auto wstr = [&](std::uint32_t va) -> std::string {
        std::string s;
        for (std::uint32_t k = 0; k < 120; ++k) {
            auto o = off(va + 2 * k);
            if (!o) break;
            const auto c = pe::u16(b, *o);
            if (c == 0) break;
            s += c < 0x80 ? static_cast<char>(c) : '?';
        }
        return s;
    };
    print(std::format("\n=== {} (image base 0x{:X}) ===\n", game.filename().string(), imageBase));

    // Menu item records, 0x2C bytes: kind, a, b, chain, literal label,
    // value text / list, label id, widget type, storage, max, flags.
    auto items = [&](const char* what, std::uint32_t va, int count) {
        print(std::format("\n-- {} @0x{:08X} x{} --\n", what, va, count));
        for (int i = 0; i < count; ++i) {
            const std::uint32_t r = va + static_cast<std::uint32_t>(i) * 0x2C;
            if (!w(r)) { print("  (outside the file)\n"); return; }
            const auto kind = *w(r), a = *w(r + 4), bb = *w(r + 8), chain = *w(r + 12), lit = *w(r + 16), val = *w(r + 20),
                       id = *w(r + 24), type = *w(r + 28), store = *w(r + 32), mx = *w(r + 36), fl = *w(r + 40);
            std::string line = std::format("  [{}] kind 0x{:X} a 0x{:08X} b 0x{:X} chain 0x{:08X} label {} {} type {} store 0x{:08X} max {} flags 0x{:X}",
                                           i, kind, a, bb, chain, id, label(id), type, store, mx, fl);
            if (lit) line += std::format(" literal \"{}\"", wstr(lit));
            if (val) line += std::format(" value@0x{:08X}", val);
            if (chain && w(chain)) line += std::format(" | chain: kind 0x{:X} a 0x{:08X} b 0x{:X}", *w(chain), *w(chain + 4), *w(chain + 8));
            print(line + "\n");
        }
    };
    items("main menu (screen 0)", 0x614838, 5);
    items("screen 2", 0x614938, 4);
    items("screen 7", 0x614E38, 3);
    items("options (screen 0x0D)", 0x614A08, 7);
    items("controls (screen 0x0F)", 0x6145D8, 7);
    items("key bindings (screen 0x10)", 0x6141B8, 24);
    items("yes/no (screen 0x1A)", 0x614B40, 2);
    items("graphics (screen 0x25)", 0x617990, 5);
    items("accept row", 0x614F1C, 1);
    // Rows whose action is set by code at start-up (static initialisers):
    // every "mov dword [addr], imm32" (C7 05) and "mov [addr], reg" (A3 /
    // 89 05..3D) into the tables, as record index and field offset. The
    // key-binding rows' message {kind, handler, slot} is written this way.
    auto stores = [&](const char* what, std::uint32_t va, int count) {
        const std::uint32_t end = va + static_cast<std::uint32_t>(count) * 0x2C;
        print(std::format("\n-- code stores into {} @0x{:08X}..0x{:08X} --\n", what, va, end));
        static const char* regs[8] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
        int found = 0;
        for (const auto& sec : secs) {
            const std::size_t lo = sec.raw, hi = std::min<std::size_t>(b.size(), static_cast<std::size_t>(sec.raw) + sec.rawSize);
            for (std::size_t o = lo; o + 10 <= hi; ++o) {
                const auto op = static_cast<std::uint8_t>(b[o]);
                std::size_t at = 0;
                std::string value;
                if (op == 0xC7 && static_cast<std::uint8_t>(b[o + 1]) == 0x05) {
                    at = o + 2;
                    value = std::format("0x{:X}", pe::u32(b, o + 6));
                } else if (op == 0xA3) {
                    at = o + 1;
                    value = "eax";
                } else if (op == 0x89 && (static_cast<std::uint8_t>(b[o + 1]) & 0xC7) == 0x05) {
                    at = o + 2;
                    value = regs[(static_cast<std::uint8_t>(b[o + 1]) >> 3) & 7];
                } else if (op == 0xC7 && (static_cast<std::uint8_t>(b[o + 1]) & 0xF8) == 0x80 && (static_cast<std::uint8_t>(b[o + 1]) & 7) != 4) {
                    // mov dword [reg + table], imm32 (a loop over rows)
                    at = o + 2;
                    value = std::format("0x{:X} (indexed by {})", pe::u32(b, o + 6), regs[static_cast<std::uint8_t>(b[o + 1]) & 7]);
                } else if (op == 0xC7 && static_cast<std::uint8_t>(b[o + 1]) == 0x84 && o + 11 <= hi) {
                    at = o + 3;
                    value = std::format("0x{:X} (indexed, sib 0x{:02X})", pe::u32(b, o + 7), static_cast<std::uint8_t>(b[o + 2]));
                } else {
                    continue;
                }
                const std::uint32_t dst = pe::u32(b, at);
                if (dst < va || dst >= end) continue;
                const std::uint32_t codeVa = static_cast<std::uint32_t>(o - sec.raw) + sec.va + imageBase;
                const std::uint32_t rel = dst - va;
                print(std::format("  code 0x{:08X}: row {} +0x{:02X} = {}\n", codeVa, rel / 0x2C, rel % 0x2C, value));
                if (++found > 400) { print("  (more)\n"); return; }
            }
        }
        if (!found) print("  none\n");
    };
    stores("key bindings (screen 0x10)", 0x6141B8, 24);
    stores("main menu (screen 0)", 0x614838, 5);
    stores("screen 2", 0x614938, 4);
    stores("screen 7", 0x614E38, 3);
    stores("controls (screen 0x0F)", 0x6145D8, 7);
    stores("graphics (screen 0x25)", 0x617990, 5);
    items("cancel row", 0x614EF0, 1);
    print("\n-- 16-byte messages (kind, a, b, chain) --\n");
    for (std::uint32_t va : {0x613EB4u, 0x614F48u, 0x614758u, 0x6147B4u}) {
        if (!w(va)) continue;
        print(std::format("  @0x{:08X}: 0x{:X} 0x{:08X} 0x{:X} 0x{:08X}\n", va, *w(va), *w(va + 4), *w(va + 8), *w(va + 12)));
    }
    auto ids = [&](const char* what, std::uint32_t va, int count) {
        print(std::format("\n-- {} @0x{:08X} --\n", what, va));
        for (int i = 0; i < count; ++i)
            if (auto v = w(va + 4u * static_cast<std::uint32_t>(i))) print(std::format("  [{}] {} {}\n", i, *v, label(*v)));
    };
    ids("difficulty labels", 0x614798, 3);
    ids("rank names", 0x5ECB8C, 8);
    ids("options choice ids (sound mode?)", 0x5ED078, 6);
    ids("MP map description table (mode 0xB)", 0x5EC95C, 11);
    ids("MP map description table", 0x5EC988, 11);
    ids("arcade index -> level", 0x5E9FC4, 12);
    print("\n-- on/off textures, splash entries --\n");
    for (std::uint32_t va : {0x614ECCu, 0x614ED0u, 0x614ED4u})
        if (auto v = w(va)) print(std::format("  @0x{:08X} -> 0x{:08X} \"{}\"\n", va, *v, str(*v)));
    for (std::uint32_t i = 0; i < 3; ++i) {
        const std::uint32_t r = 0x5ECBF0 + i * 16;
        if (auto n = w(r)) print(std::format("  splash {}: \"{}\" {} x {} movie {}\n", i, str(*n), w(r + 4).value_or(0), w(r + 8).value_or(0),
                                             w(r + 12).value_or(0) & 0xFF));
    }
    print("\n-- rank thresholds (4 per level), story then arcade --\n");
    for (std::uint32_t base : {0x5EA1A0u, 0x5EA260u}) {
        std::string line = std::format("  @0x{:08X}:", base);
        for (std::uint32_t i = 0; i < 48; ++i) line += std::format(" {}", w(base + 4 * i).value_or(0));
        print(line + "\n");
    }
    print("\n-- default key tables (29 slots each): 3 presets, then 3 AZERTY presets --\n");
    for (std::uint32_t base : {0x5F7740u, 0x5F7828u})
        for (std::uint32_t p = 0; p < 3; ++p) {
            std::string line = std::format("  @0x{:08X}:", base + p * 0x74);
            for (std::uint32_t i = 0; i < 29; ++i) line += std::format(" {:X}", w(base + p * 0x74 + 4 * i).value_or(0));
            print(line + "\n");
        }
    print("\n-- text spacing S0, S1 --\n");
    print(std::format("  0x006212EC {}  0x006212F0 {}\n", f32(0x6212EC), f32(0x6212F0)));
    print("\n-- front-end float constants --\n");
    for (std::uint32_t va : {0x5E4750u, 0x5ED978u, 0x5ED9DCu, 0x5ED9E0u, 0x5ECD70u, 0x5EA4E4u, 0x5EDB18u, 0x5E83C0u})
        print(std::format("  0x{:08X} {}\n", va, f32(va)));
    for (std::uint32_t va = 0x5ECBD0; va < 0x5ECC60; va += 4) print(std::format("  0x{:08X} {}\n", va, f32(va)));
    for (std::uint32_t va = 0x5ED900; va < 0x5EDB40; va += 4) {
        const float f = f32(va);
        if (f != 0 && std::isfinite(f) && std::fabs(f) > 1e-6f && std::fabs(f) < 1e6f) print(std::format("  0x{:08X} {}\n", va, f));
    }

    // The menu's camera cutscenes are named "cam 1".."cam 5" in .rdata and
    // found by name with 0x490DE0, from code the export does not hold. Every
    // place in the code that holds one of those addresses (or the floats
    // next to them, or calls 0x490DE0), with the bytes around it, for
    // decoding the original's camera order by hand (docs/CUTSCENES.md 9).
    print("\n-- menu cameras: code referring to the 'cam N' names, 0x5ECC90/0x5ECC98, calls to 0x490DE0 --\n");
    std::vector<std::pair<std::uint32_t, std::string>> wanted;
    for (const char* name : {"cam 1", "cam 2", "cam 3", "cam 4", "cam 5", "psi judge 1", "efx"}) {
        const std::string n(name);
        for (const auto& sc : secs) {
            for (std::size_t o = sc.raw; o + n.size() + 1 <= std::min<std::size_t>(b.size(), std::size_t(sc.raw) + sc.rawSize); ++o) {
                if (std::memcmp(b.data() + o, n.data(), n.size()) != 0 || b[o + n.size()] != std::byte{0}) continue;
                if (o > 0 && std::isprint(static_cast<unsigned char>(b[o - 1])) && b[o - 1] != std::byte{'?'} && b[o - 1] != std::byte{'B'}) continue;
                wanted.push_back({static_cast<std::uint32_t>(o - sc.raw + sc.va + imageBase), "'" + n + "'"});
            }
        }
    }
    wanted.push_back({0x5ECC90u, "float 0x5ECC90"});
    wanted.push_back({0x5ECC98u, "float 0x5ECC98"});
    for (const auto& [va, what] : wanted) print(std::format("  {} at 0x{:08X}\n", what, va));
    auto dump = [&](std::size_t at, std::uint32_t siteVa) {
        const std::size_t from = at >= 96 ? at - 96 : 0, to = std::min(b.size(), at + 160);
        for (std::size_t row = from; row < to; row += 16) {
            std::string line = std::format("      0x{:08X}", static_cast<std::uint32_t>(siteVa - (at - row)));
            for (std::size_t k = row; k < std::min(to, row + 16); ++k) line += std::format(" {:02X}", static_cast<unsigned>(b[k]));
            print(line + "\n");
        }
    };
    const auto& text0 = secs.front(); // .text
    std::size_t hits = 0;
    for (std::size_t o = text0.raw; o + 5 <= std::min<std::size_t>(b.size(), std::size_t(text0.raw) + text0.rawSize) && hits < 40; ++o) {
        const std::uint32_t site = static_cast<std::uint32_t>(o - text0.raw + text0.va + imageBase);
        std::string what;
        const auto v = pe::u32(b, o);
        for (const auto& [va, name] : wanted)
            if (v == va) what = name;
        if (what.empty() && static_cast<unsigned char>(b[o]) == 0xE8 &&
            static_cast<std::uint32_t>(site + 5 + static_cast<std::int32_t>(pe::u32(b, o + 1))) == 0x490DE0u)
            what = "call 0x490DE0";
        if (what.empty()) continue;
        ++hits;
        print(std::format("  {} at 0x{:08X}:\n", what, site));
        dump(o, site);
    }
    if (hits == 0) print("  none in .text\n");
}

// Runs every analysis in one pass and writes a single text file to share.
// It holds structure only (file names, sizes, tags, short hex samples of
// headers), never whole game files.
int cmdReport(const stdfs::path& root, const stdfs::path& outPath, bool everything) {
    std::FILE* f = std::fopen(outPath.string().c_str(), "wb");
    if (!f) throw std::runtime_error("cannot write " + outPath.string());
    g_out = f;
    auto section = [](const std::string& title) { print(std::format("\n\n######## {} ########\n\n", title)); };
    auto guarded = [&](const std::string& title, auto&& fn) {
        section(title);
        std::fprintf(stderr, "report: %s\n", title.c_str());
        try { fn(); } catch (const std::exception& e) { print(std::format("ERROR: {}\n", e.what())); }
    };

    // The small sections about current questions come first, so a report
    // cut short in an upload still holds them.
    guarded("lifts, buttons and pickups: ENTI 0x15 path followers, ENTI 0x17 switches, ENTI 8 pickups", [&] { liftReport(root); });
    guarded("breakables: SHAP FRAG keys, FRAG sets, breakable props and targets (ENTI 0x8007) per story level", [&] { breakablesReport(root); });
    guarded("table guns: SP_00 chunks near the weapon table's markers", [&] { tableGunReport(root); });
    guarded("gun models: the meshes in each gun's file", [&] { gunModelReport(root); });
    guarded("navigation: NAV1 decoded (nodes, links, SP_00 in full)", [&] { navigationReport(root); });
    guarded("arrest: voice and speech category tables, crime table, Dredd's speech files, gloss lookup pixels", [&] { arrestReport(root); });
    guarded("gloss: character textures' alpha, and textures named like gloss or environment maps", [&] { glossReport(root); });
    guarded("speech files: RIFF chunks (lip or mouth data?)", [&] { speechChunkReport(root); });
    guarded("speech: tannoys (ENTI 0x8016), script lines and HUD text; objectives (objs) and marker points (ENTI 0x800B)", [&] { speechReport(root); });
    guarded("visibility: MLIN lists against the Env objects", [&] { visibilityReport(root); });
    guarded("beams: cutscene events of type 9", [&] { beamReport(root); });
    guarded("particles: ENTI 0xA emitters", [&] { particleReport(root); });
    guarded("ambience: PHON emitters of SP_00, SP_01 and SP_Menu, flags and switches", [&] { ambienceReport(root); });
    guarded("front end: string table, menu tables from Dredd.exe", [&] { frontendReport(root); });
    guarded("executable: Dredd.exe header, sections, imports, RTTI class names, gameplay strings", [&] { executableReport(root); });
    guarded("entities: ENTI types, plrd", [&] { entityReport(root); });
    guarded("entity models: mesh hashes and resource names inside ENTI", [&] { entityModelReport(root); });
    guarded("npc templates: names, models, raw records", [&] { npcReport(root); });
    guarded("hud weapon: Lawgiver.asr parts, bounds, skeleton chunks", [&] { hudWeaponReport(root); });
    guarded("stored messages: SMSG decoded, ids, targets, music messages", [&] { storedMessageReport(root); });
    guarded("cutscenes: SP_Menu and SP_02End multi-part models, skeletons, CUTS/CTAC/CTAT/CTEV/CTTR/CRNA chunks and type 3/0xA entities, word for word", [&] { cutsceneDump(root); });
    guarded("hud files: chunks and sprite atlases of graphics/HUD and graphics/frontend/menus.asr", [&] { hudFileReport(root); });
    guarded("level script: logic records decoded, what starts each level", [&] { levelScriptReport(root); });
    guarded("level script dump: SP_00, SP_01 and SP_Menu records, list senders, volumes at doors and characters", [&] { levelScriptDump(root); });
    guarded("script run: our level script for 5 s per story level; SP_00, SP_01 and SP_Menu lists with targets", [&] { scriptRunReport(root); });
    guarded("music cues: ENTI 0x18 decoded, the stored messages aimed at each", [&] { musicCueReport(root); });
    guarded("music sources: 0x35 records outside SMSG, cutscene events by type", [&] { musicSourceReport(root); });
    guarded("menu music: the menu level and front-end files, music strings everywhere", [&] { menuMusicReport(root); });
    guarded("movers: ENTI 0x13 paths, speeds, sounds, mesh bounds", [&] { moverReport(root); });
    guarded("placed meshes: the copy, TEXT and texture alpha the game view uses (SP_00, SP_01)", [&] { placedMeshTextureReport(root); });
    guarded("pickups and other placed objects: every record of ENTI 0x8016, 0x8004, 0x8009, 0x8010, 0x15", [&] { pickupReport(root); });
    guarded("level materials: TEXT, TXFL and MTRL of each level", [&] { levelMaterialReport(root); });
    guarded("survey", [&] { cmdSurvey(root); });
    guarded("scan", [&] { cmdScan(root); });
    guarded("tags (field analysis, 3 samples, 64 bytes each)", [&] { cmdTags(root, "", 3, 64, true); });

    guarded("validate: every decoder against every chunk", [&] { cmdValidate(root); });
    guarded("resources: types, extensions, samples of unknown types", [&] { resourceSamples(root); });
    guarded("level structure: EMOD and field statistics", [&] { levelStats(root); });
    guarded("resource dumps: Env (level mesh?), unknown type 0, rigid mesh trailing bytes", [&] { resourceDumps(root); });
    // Finished areas (animations, audio) only with "all": they are slow.
    if (everything) {
        guarded("animations: HCAN key data hypotheses", [&] { animationHypotheses(root); });
        guarded("animations: HCAN key data", [&] { animationSamples(root); });
        guarded("audio: Bink, WAV formats, speech ids, sound mappings, esfx, MRVB, music references", [&] { audioReport(root); });
    }
    guarded("navigation: NAV1, MLIN, 4 KiB", [&] { deepSamples(root, {"NAV1", "MLIN"}, 1, 4096); });
    guarded("animation tables: ATBL decoded, rows and columns per stance", [&] { animationTableReport(root); });
    guarded("animation names: every HCAN with bone count and duration", [&] { animationNameReport(root); });
    guarded("movies: FMVs headers and what the video decoder needs", [&] { movieReport(root); });
    guarded("character animation: skeleton, clips and motion per model (as the game view does it)", [&] { actorAnimationReport(root); });
    guarded("deep samples of other undecoded chunks (2 per tag/version, 384 bytes)", [&] {
        deepSamples(root, {"HCAN", "HMPT", "SHPD", "LITE", "SKYB",
                           "WTHR", "CUTS", "ATBL", "PTXT", "TTXT", "SMSG", "SNDN", "MTNM", "FRAG", "STPS", "FNFO",
                           "PHON", "MRVB", "esfx", "plrd", "hobo", "objs", "npct", "PCLT", "SHSN", "CRNA",
                           "CTAC", "CTAT", "CTEV", "CTTR", "HTXT", "LTXT"},
                     2, 384);
    });

    std::vector<stdfs::path> cmp, images, saves;
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        const auto ext = fs::toLower(it->path().extension().string());
        auto prefix = fs::readFilePrefix(it->path(), 8).value_or(std::vector<std::byte>{});
        if (asura::detect(prefix) == asura::ContainerKind::Cmp) cmp.push_back(it->path());
        else if (ext == ".dds" || ext == ".tga") images.push_back(it->path());
        else if (ext == ".dsg") saves.push_back(it->path());
    }
    guarded("images", [&] {
        for (const auto& img : images) {
            try { cmdTexture(img, nullptr); }
            catch (const std::exception& e) { print(std::format("{}: ERROR {}\n", img.filename().string(), e.what())); }
        }
    });
    guarded("save games (whole file)", [&] {
        for (const auto& o : saves) {
            print(std::format("{} ({} bytes)\n", stdfs::relative(o, root, ec).generic_string(), stdfs::file_size(o, ec)));
            hexBlock(fs::readFilePrefix(o, 4096).value_or(std::vector<std::byte>{}), 4096);
        }
    });

    g_out = stdout;
    std::fclose(f);
    print(std::format("report written to {}\n", outPath.string()));
    return 0;
}

// A Bink file: header, audio tracks, and a full decode of each track. With an
// output path, writes track 0 as raw interleaved 32-bit floats.
int cmdBink(const stdfs::path& file, const std::string& out) {
    auto raw = fs::readFile(file);
    if (!raw) { std::fprintf(stderr, "cannot read %s\n", file.string().c_str()); return 1; }
    const auto f = bink::parse(*raw);
    std::printf("BIK%c: %u frames at %u/%u fps, %ux%u, video flags 0x%X, %zu audio track(s)\n", f.version, f.frameCount, f.fpsNumerator,
                f.fpsDenominator, f.width, f.height, f.videoFlags, f.tracks.size());
    for (std::size_t t = 0; t < f.tracks.size(); ++t) {
        const auto& tr = f.tracks[t];
        bink::AudioDecoder dec(tr.sampleRate, tr.channels(), tr.usesDct());
        std::vector<float> pcm;
        const auto packets = bink::audioPackets(f, *raw, t);
        std::size_t failed = 0;
        for (const auto& p : packets) failed += dec.decodePacket(p, pcm) ? 0 : 1;
        float peak = 0;
        double sq = 0;
        for (float v : pcm) { peak = std::max(peak, std::fabs(v)); sq += static_cast<double>(v) * v; }
        std::printf("  track %zu id %u: %u Hz, %d ch, %s, flags 0x%04X; %zu packets, %zu blocks (frame %u, %zu bands), %zu failed; "
                    "%.2f s, peak %.3f, rms %.4f\n",
                    t, tr.id, tr.sampleRate, tr.channels(), tr.usesDct() ? "DCT" : "RDFT", tr.flags, packets.size(), dec.blocks, dec.frameLength(),
                    dec.bands(), failed, static_cast<double>(pcm.size()) / tr.channels() / tr.sampleRate, peak,
                    pcm.empty() ? 0.0 : std::sqrt(sq / static_cast<double>(pcm.size())));
        if (t == 0 && !out.empty()) {
            std::FILE* o = std::fopen(out.c_str(), "wb");
            if (!o) { std::fprintf(stderr, "cannot write %s\n", out.c_str()); return 1; }
            std::fwrite(pcm.data(), sizeof(float), pcm.size(), o);
            std::fclose(o);
        }
    }
    return 0;
}

int usage() {
    std::fputs("usage:\n"
               "  asura-tool survey     <game dir>\n"
               "  asura-tool scan       <game dir>\n"
               "  asura-tool info       <file>\n"
               "  asura-tool chunks     <file>\n"
               "  asura-tool decompress <file> <out file>\n"
               "  asura-tool extract    <file> <out dir>\n"
               "  asura-tool tags       <game dir> [TAG]\n"
               "  asura-tool resources  <file>\n"
               "  asura-tool extract-resources <file> <out dir>\n"
               "  asura-tool texture    <in.dds|in.tga> [out.tga]\n"
               "  asura-tool install    <source dir> <dest dir>\n"
               "  asura-tool report     <game dir> <out.txt> [all]  write one shareable text file (all: also the finished\n"
               "                        animation and audio sections, which are slow)\n"
               "  asura-tool list       <game dir>             every resource in the install\n"
               "  asura-tool export     <game dir> <out dir> [textures|sounds|models|levels|all]\n"
               "  asura-tool validate   <game dir>             check every chunk decoder against all data\n"
               "  asura-tool bink       <file.bik> [out.f32]   Bink header and audio decode (track 0 to raw floats)\n"
               "  asura-tool bink-yuv   <file.bik> <out.yuv>   Bink video decoded to raw YUV 4:2:0 frames\n", stderr);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) return usage();
    const std::string cmd = argv[1];
    try {
        if (cmd == "survey") return cmdSurvey(argv[2]);
        if (cmd == "scan") return cmdScan(argv[2]);
        if (cmd == "info") return cmdInfo(argv[2]);
        if (cmd == "chunks") return cmdChunks(argv[2]);
        if (cmd == "decompress" && argc >= 4) return cmdDecompress(argv[2], argv[3]);
        if (cmd == "extract" && argc >= 4) return cmdExtract(argv[2], argv[3]);
        if (cmd == "tags") return cmdTags(argv[2], argc >= 4 ? argv[3] : "");
        if (cmd == "resources") return cmdResources(argv[2]);
        if (cmd == "extract-resources" && argc >= 4) return cmdExtractResources(argv[2], argv[3]);
        if (cmd == "texture") {
            stdfs::path out = argc >= 4 ? stdfs::path(argv[3]) : stdfs::path();
            return cmdTexture(argv[2], argc >= 4 ? &out : nullptr);
        }
        if (cmd == "list") return cmdList(argv[2]);
        if (cmd == "validate") return cmdValidate(argv[2]);
        if (cmd == "bink") return cmdBink(argv[2], argc >= 4 ? argv[3] : "");
        if (cmd == "bink-yuv" && argc >= 4) return cmdBinkYuv(argv[2], argv[3]);
        if (cmd == "export" && argc >= 4) return cmdExport(argv[2], argv[3], argc >= 5 ? argv[4] : "all");
        if (cmd == "report" && argc >= 4) return cmdReport(argv[2], argv[3], argc >= 5 && std::string(argv[4]) == "all");
        if (cmd == "install" && argc >= 4) return cmdInstall(argv[2], argv[3]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return usage();
}
