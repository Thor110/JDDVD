#pragma once
// Imports game data from a source the user owns into the engine's data folder.
//
// Supported sources (detected by layout, not by store):
//   - an installed copy: GOG, Steam, or a retail install already on disk
//   - a disc or disc image whose data folders are stored unpacked
// Discs whose data sits inside installer archives (InstallShield .cab and so
// on) are detected and reported; unpacking those is still to do.
//
// Confirmed layout (GOG 2.0.0.11): Dredd.exe, envs/*.pc, Fonts/*.asr,
// FMVs/*.bik, Sounds/{Music,Spch_En}/..., Graphics/..., conf/...

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace jddvd::install {

enum class SourceKind { NotFound, GameFolder, PackedDisc, Unknown };

struct SourceInfo {
    SourceKind kind = SourceKind::NotFound;
    std::filesystem::path dataRoot; // folder holding envs/ etc.
    std::string description;
};

SourceInfo inspect(const std::filesystem::path& source);

struct Result {
    std::uint64_t copied = 0, unchanged = 0, skipped = 0, bytes = 0;
    std::vector<std::string> errors;
};

using Progress = std::function<void(const std::string& relativePath, std::uint64_t index, std::uint64_t total)>;

// True for files that are part of the game data (as opposed to the original
// executable, DRM-free store wrappers, uninstallers and so on).
bool isGameDataFile(const std::filesystem::path& relative);

// Copies game data from `info.dataRoot` into `destination`. Files already
// present with the same size are left alone, so an interrupted install resumes.
Result run(const SourceInfo& info, const std::filesystem::path& destination, const Progress& progress = {});

} // namespace jddvd::install
