#pragma once
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
#include <string>

namespace jddvd::fs {

namespace stdfs = std::filesystem;

std::optional<std::vector<std::byte>> readFile(const stdfs::path& path);
std::optional<std::vector<std::byte>> readFilePrefix(const stdfs::path& path, std::size_t maxBytes);
bool writeFile(const stdfs::path& path, std::span<const std::byte> data);

// The original game was written for Windows, so paths stored inside the data
// files ("Textures\\Foo.TGA") assume a case-insensitive filesystem with
// backslash separators. Resolve such a path relative to `root` on any OS.
std::optional<stdfs::path> resolveCaseInsensitive(const stdfs::path& root, std::string_view gamePath);

std::string toLower(std::string_view s);

} // namespace jddvd::fs
