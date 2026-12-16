#include "install/Installer.hpp"

#include "core/FileSystem.hpp"

#include <format>

namespace jddvd::install {
namespace stdfs = std::filesystem;

namespace {

bool looksLikeGameFolder(const stdfs::path& dir) {
    auto envs = fs::resolveCaseInsensitive(dir, "envs");
    std::error_code ec;
    return envs && stdfs::is_directory(*envs, ec);
}

bool hasPackedInstallerFiles(const stdfs::path& dir) {
    std::error_code ec;
    for (const auto& e : stdfs::directory_iterator(dir, ec)) {
        const auto ext = fs::toLower(e.path().extension().string());
        const auto name = fs::toLower(e.path().filename().string());
        if (ext == ".cab" || ext == ".hdr" || name == "setup.exe" || name == "autorun.inf") return true;
    }
    return false;
}

} // namespace

SourceInfo inspect(const stdfs::path& source) {
    SourceInfo info;
    std::error_code ec;
    if (!stdfs::is_directory(source, ec)) {
        info.description = "folder does not exist";
        return info;
    }
    if (looksLikeGameFolder(source)) {
        info.kind = SourceKind::GameFolder;
        info.dataRoot = source;
        info.description = "game folder with envs/";
        return info;
    }
    // Discs and store layouts sometimes nest the game one level down.
    for (const auto& e : stdfs::directory_iterator(source, ec)) {
        if (e.is_directory(ec) && looksLikeGameFolder(e.path())) {
            info.kind = SourceKind::GameFolder;
            info.dataRoot = e.path();
            info.description = std::format("game folder in subfolder '{}'", e.path().filename().string());
            return info;
        }
    }
    if (hasPackedInstallerFiles(source)) {
        info.kind = SourceKind::PackedDisc;
        info.dataRoot = source;
        info.description = "disc with packed installer archives (not supported yet - "
                           "please send a file listing of the disc)";
        return info;
    }
    info.kind = SourceKind::Unknown;
    info.description = "no envs/ folder found";
    return info;
}

bool isGameDataFile(const stdfs::path& relative) {
    const auto ext = fs::toLower(relative.extension().string());
    const auto name = fs::toLower(relative.filename().string());
    for (const char* e : {".exe", ".dll", ".ico", ".lnk", ".pdf", ".dsg", ".url"})
        if (ext == e) return false;
    for (const char* prefix : {"unins", "goggame", "gog", "gfw_", "steam_", "eula", "readme"})
        if (name.rfind(prefix, 0) == 0) return false;
    return true;
}

Result run(const SourceInfo& info, const stdfs::path& destination, const Progress& progress) {
    Result result;
    if (info.kind != SourceKind::GameFolder) {
        result.errors.push_back("source is not a supported game folder: " + info.description);
        return result;
    }
    std::vector<stdfs::path> files;
    std::error_code ec;
    for (auto it = stdfs::recursive_directory_iterator(info.dataRoot, ec);
         it != stdfs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) continue;
        auto rel = stdfs::relative(it->path(), info.dataRoot, ec);
        if (isGameDataFile(rel)) files.push_back(rel);
        else ++result.skipped;
    }
    for (std::uint64_t i = 0; i < files.size(); ++i) {
        const auto& rel = files[i];
        if (progress) progress(rel.generic_string(), i, files.size());
        const auto src = info.dataRoot / rel, dst = destination / rel;
        std::error_code e1, e2;
        const auto srcSize = stdfs::file_size(src, e1);
        if (!e1 && stdfs::exists(dst, e2) && stdfs::file_size(dst, e2) == srcSize) {
            ++result.unchanged;
            continue;
        }
        stdfs::create_directories(dst.parent_path(), e2);
        if (!stdfs::copy_file(src, dst, stdfs::copy_options::overwrite_existing, e2)) {
            result.errors.push_back(std::format("{}: {}", rel.generic_string(), e2.message()));
            continue;
        }
        ++result.copied;
        result.bytes += srcSize;
    }
    return result;
}

} // namespace jddvd::install
