#include "engine/GameData.hpp"

#include "formats/DataSurvey.hpp"

#include <cstdlib>

namespace jddvd {
namespace {

std::size_t countAsura(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return 0;
    // A cap keeps startup fast; we only need to know the data is there.
    return static_cast<std::size_t>(survey::run(dir, 4000).asuraFiles);
}

std::vector<std::pair<std::filesystem::path, std::string>> candidates(
    const std::optional<std::filesystem::path>& explicitPath) {
    std::vector<std::pair<std::filesystem::path, std::string>> out;
    if (explicitPath) out.emplace_back(*explicitPath, "--data");
    if (const char* env = std::getenv("JDDVD_DATA"); env && *env) out.emplace_back(env, "JDDVD_DATA");
    out.emplace_back("gamedata", "./gamedata");
#if defined(_WIN32)
    // Folder names are best guesses for the GOG release - adjust once confirmed.
    for (const char* p : {"C:/GOG Games/Judge Dredd - Dredd vs Death",
                          "C:/GOG Games/Judge Dredd Dredd vs Death",
                          "C:/Program Files (x86)/GOG Galaxy/Games/Judge Dredd - Dredd vs Death",
                          "C:/Program Files (x86)/GOG.com/Judge Dredd - Dredd vs Death"})
        out.emplace_back(p, "default install path");
#else
    if (const char* home = std::getenv("HOME"); home && *home) {
        std::filesystem::path h(home);
#if defined(__APPLE__)
        out.emplace_back(h / "Library/Application Support/JDDVD/gamedata", "user data dir");
#else
        out.emplace_back(h / ".local/share/jddvd/gamedata", "user data dir");
#endif
        out.emplace_back(h / "GOG Games/Judge Dredd - Dredd vs Death", "default install path");
    }
#endif
    return out;
}

} // namespace

std::optional<GameDataLocation> locateGameData(const std::optional<std::filesystem::path>& explicitPath,
                                               std::vector<std::string>* triedOut) {
    for (const auto& [path, source] : candidates(explicitPath)) {
        if (triedOut) triedOut->push_back(path.string());
        if (std::size_t n = countAsura(path)) return GameDataLocation{path, source, n};
        if (source == "--data") break; // an explicit path that fails is an error, don't silently fall back
    }
    return std::nullopt;
}

} // namespace jddvd
