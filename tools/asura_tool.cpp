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

#include "core/BinaryReader.hpp"
#include "core/FileSystem.hpp"
#include "formats/DataSurvey.hpp"
#include "formats/asura/AsuraArchive.hpp"
#include "formats/asura/Resources.hpp"
#include "formats/image/Image.hpp"
#include "install/Installer.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <set>

#include <cstdio>
#include <exception>
#include <format>
#include <map>
#include <string>
#include <vector>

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
    if (asura::detect(*raw) == asura::ContainerKind::Cmp) {
        // Unknown compressor: show the header so it can be identified.
        print(std::format("kind:        {}\nstored size: {}\nheader:\n", asura::toString(asura::ContainerKind::Cmp), raw->size()));
        for (std::size_t off = 0; off < 64 && off < raw->size(); off += 16)
            print(std::format("  {:04X}  {}\n", off, asura::hexPreview(std::span<const std::byte>(*raw).subspan(off), 16)));
        BinaryReader r(*raw);
        r.seek(8);
        print("  dwords after magic:");
        for (int i = 0; i < 6 && r.remaining() >= 4; ++i) print(std::format(" {}", r.u32()));
        print("\n");
        return 0;
    }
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
        if (kind == asura::ContainerKind::Unknown || kind == asura::ContainerKind::Cmp) continue;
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

// Runs every analysis in one pass and writes a single text file to share.
// It holds structure only (file names, sizes, tags, short hex samples of
// headers), never whole game files.
int cmdReport(const stdfs::path& root, const stdfs::path& outPath) {
    std::FILE* f = std::fopen(outPath.string().c_str(), "wb");
    if (!f) throw std::runtime_error("cannot write " + outPath.string());
    g_out = f;
    auto section = [](const std::string& title) { print(std::format("\n\n######## {} ########\n\n", title)); };
    auto guarded = [&](const std::string& title, auto&& fn) {
        section(title);
        std::fprintf(stderr, "report: %s\n", title.c_str());
        try { fn(); } catch (const std::exception& e) { print(std::format("ERROR: {}\n", e.what())); }
    };

    guarded("survey", [&] { cmdSurvey(root); });
    guarded("scan", [&] { cmdScan(root); });
    guarded("tags (field analysis, 8 samples, 96 bytes each)", [&] { cmdTags(root, "", 8, 96, true); });

    std::vector<stdfs::path> containers, images, others;
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(root, ec); it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec)) continue;
        const auto ext = fs::toLower(it->path().extension().string());
        auto prefix = fs::readFilePrefix(it->path(), 8).value_or(std::vector<std::byte>{});
        if (asura::detect(prefix) != asura::ContainerKind::Unknown) containers.push_back(it->path());
        else if (ext == ".dds" || ext == ".tga") images.push_back(it->path());
        else if (ext == ".dsg") others.push_back(it->path());
    }
    std::sort(containers.begin(), containers.end());
    std::sort(images.begin(), images.end());

    for (const auto& c : containers) {
        const auto rel = stdfs::relative(c, root, ec).generic_string();
        auto prefix = fs::readFilePrefix(c, 8).value_or(std::vector<std::byte>{});
        if (asura::detect(prefix) == asura::ContainerKind::Cmp) {
            guarded("AsuraCmp header: " + rel, [&] { cmdInfo(c); });
            continue;
        }
        guarded("info: " + rel, [&] { cmdInfo(c); });
        guarded("resources (first 40): " + rel, [&] { cmdResources(c, 40); });
    }
    guarded("images", [&] {
        for (const auto& img : images) {
            try { cmdTexture(img, nullptr); }
            catch (const std::exception& e) { print(std::format("{}: ERROR {}\n", img.filename().string(), e.what())); }
        }
    });
    guarded("save games (first 128 bytes)", [&] {
        for (const auto& o : others) {
            auto bytes = fs::readFilePrefix(o, 128).value_or(std::vector<std::byte>{});
            print(std::format("{} ({} bytes)\n", stdfs::relative(o, root, ec).generic_string(), stdfs::file_size(o, ec)));
            for (std::size_t off = 0; off < bytes.size(); off += 16)
                print(std::format("  {:04X}  {}\n", off, asura::hexPreview(std::span<const std::byte>(bytes).subspan(off), 16)));
        }
    });

    g_out = stdout;
    std::fclose(f);
    print(std::format("report written to {}\n", outPath.string()));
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
               "  asura-tool report     <game dir> <out.txt>   run everything, write one shareable text file\n", stderr);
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
        if (cmd == "report" && argc >= 4) return cmdReport(argv[2], argv[3]);
        if (cmd == "install" && argc >= 4) return cmdInstall(argv[2], argv[3]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return usage();
}
