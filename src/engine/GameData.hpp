#pragma once
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace jddvd {

struct GameDataLocation {
    std::filesystem::path root;
    std::string source;       // how it was found: "--data", "JDDVD_DATA", ...
    std::size_t levelFiles = 0; // Asura containers in envs/
};

// Where `jddvd --install` puts imported data (per-user, writable).
std::filesystem::path installedDataDir();

// Search order: explicit path, $JDDVD_DATA, ./gamedata, the per-user install
// folder, then known store install paths. A folder counts as game data when it
// has an envs/ folder holding Asura containers.
std::optional<GameDataLocation> locateGameData(const std::optional<std::filesystem::path>& explicitPath,
                                               std::vector<std::string>* triedOut = nullptr);

} // namespace jddvd
