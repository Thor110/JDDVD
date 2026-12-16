#pragma once
// Walks a game install and summarises what is in it: file extensions, sizes
// and leading magic bytes. This is the first step of reverse engineering any
// format - it tells us which containers exist before we try to parse them.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace jddvd::survey {

struct Bucket {
    std::uint64_t files = 0;
    std::uint64_t bytes = 0;
    std::vector<std::string> examples; // relative paths, capped
};

struct Report {
    std::uint64_t totalFiles = 0;
    std::uint64_t totalBytes = 0;
    std::uint64_t asuraFiles = 0;
    std::map<std::string, Bucket> byExtension;
    std::map<std::string, Bucket> byMagic;
};

// Printable form of the first 8 bytes, e.g. "Asura   " or "hex:4D5A9000...".
std::string describeMagic(const std::vector<std::byte>& prefix);

// maxFiles == 0 means no limit.
Report run(const std::filesystem::path& root, std::uint64_t maxFiles = 0);

} // namespace jddvd::survey
