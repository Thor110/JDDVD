// asura-tool: inspect Rebellion Asura containers from a legally owned install.
//
//   asura-tool survey     <game dir>            summarise extensions + magic bytes
//   asura-tool info       <file>                container kind and chunk tag counts
//   asura-tool chunks     <file>                list every chunk with a name hint
//   asura-tool decompress <file> <out>          write inflated AsuraZlb contents
//   asura-tool extract    <file> <out dir>      dump each chunk to NNNN_TAG.bin
//   asura-tool scan       <game dir>            chunk tag histogram across all files

#include "core/FileSystem.hpp"
#include "formats/DataSurvey.hpp"
#include "formats/asura/AsuraArchive.hpp"

#include <cstdio>
#include <exception>
#include <format>
#include <map>
#include <string>
#include <vector>

using namespace jddvd;
namespace stdfs = std::filesystem;

namespace {

void print(const std::string& s) { std::fwrite(s.data(), 1, s.size(), stdout); }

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
    auto a = loadFile(file);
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

int usage() {
    std::fputs("usage:\n"
               "  asura-tool survey     <game dir>\n"
               "  asura-tool scan       <game dir>\n"
               "  asura-tool info       <file>\n"
               "  asura-tool chunks     <file>\n"
               "  asura-tool decompress <file> <out file>\n"
               "  asura-tool extract    <file> <out dir>\n", stderr);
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
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return usage();
}
