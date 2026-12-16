#include "engine/GameData.hpp"

#include "core/FileSystem.hpp"
#include "formats/asura/AsuraArchive.hpp"

#include <SDL3/SDL.h>

#include <cstdlib>
#include <utility>

namespace jddvd {
namespace {

std::size_t countLevels(const std::filesystem::path& dir) {
    auto envs = fs::resolveCaseInsensitive(dir, "envs");
    if (!envs) return 0;
    std::size_t n = 0;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(*envs, ec)) {
        if (!e.is_regular_file(ec)) continue;
        auto prefix = fs::readFilePrefix(e.path(), 8).value_or(std::vector<std::byte>{});
        if (asura::detect(prefix) != asura::ContainerKind::Unknown) ++n;
    }
    return n;
}

std::vector<std::pair<std::filesystem::path, std::string>> candidates(
    const std::optional<std::filesystem::path>& explicitPath) {
    std::vector<std::pair<std::filesystem::path, std::string>> out;
    if (explicitPath) out.emplace_back(*explicitPath, "--data");
    if (const char* env = std::getenv("JDDVD_DATA"); env && *env) out.emplace_back(env, "JDDVD_DATA");
    out.emplace_back("gamedata", "./gamedata");
    out.emplace_back(installedDataDir(), "installed data");
#if defined(_WIN32)
    out.emplace_back("C:/GOG Games/Judge Dredd - Dredd vs Death", "GOG default"); // confirmed on GOG 2.0.0.11
    // Steam folder name is a guess until someone confirms it.
    out.emplace_back("C:/Program Files (x86)/Steam/steamapps/common/Judge Dredd Dredd vs Death", "Steam default");
#elif !defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && *home)
        out.emplace_back(std::filesystem::path(home) / ".local/share/Steam/steamapps/common/Judge Dredd Dredd vs Death",
                         "Steam default");
#endif
    return out;
}

} // namespace

std::filesystem::path installedDataDir() {
    std::filesystem::path base = "jddvd-data";
    if (char* pref = SDL_GetPrefPath("JDDVD", "JDDVD")) {
        base = std::filesystem::path(reinterpret_cast<const char8_t*>(pref));
        SDL_free(pref);
    }
    return base / "gamedata";
}

std::optional<GameDataLocation> locateGameData(const std::optional<std::filesystem::path>& explicitPath,
                                               std::vector<std::string>* triedOut) {
    for (const auto& [path, source] : candidates(explicitPath)) {
        if (triedOut) triedOut->push_back(path.string());
        if (std::size_t n = countLevels(path)) return GameDataLocation{path, source, n};
        if (source == "--data") break; // an explicit path that fails is an error, don't silently fall back
    }
    return std::nullopt;
}

} // namespace jddvd
