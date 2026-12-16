#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace jddvd {

struct GameDataLocation {
    std::filesystem::path root;
    std::string source;       // how it was found: "--data", "JDDVD_DATA", ...
    std::size_t asuraFiles = 0;
};

// Search order: explicit path, $JDDVD_DATA, ./gamedata, then common install
// locations. Returns the first directory that contains Asura container files.
std::optional<GameDataLocation> locateGameData(const std::optional<std::filesystem::path>& explicitPath,
                                               std::vector<std::string>* triedOut = nullptr);

} // namespace jddvd
