#include "core/FileSystem.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>

namespace jddvd::fs {

std::string toLower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::optional<std::vector<std::byte>> readFilePrefix(const stdfs::path& path, std::size_t maxBytes) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::vector<std::byte> data(maxBytes);
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(maxBytes));
    data.resize(static_cast<std::size_t>(in.gcount()));
    return data;
}

std::optional<std::vector<std::byte>> readFile(const stdfs::path& path) {
    std::error_code ec;
    auto size = stdfs::file_size(path, ec);
    if (ec) return std::nullopt;
    auto data = readFilePrefix(path, static_cast<std::size_t>(size));
    if (data && data->size() != size) return std::nullopt;
    return data;
}

bool writeFile(const stdfs::path& path, std::span<const std::byte> data) {
    std::error_code ec;
    if (path.has_parent_path()) stdfs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(out);
}

std::optional<stdfs::path> resolveCaseInsensitive(const stdfs::path& root, std::string_view gamePath) {
    stdfs::path current = root;
    std::string normalized(gamePath);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');

    std::size_t start = 0;
    while (start <= normalized.size()) {
        std::size_t end = normalized.find('/', start);
        if (end == std::string::npos) end = normalized.size();
        std::string_view part(normalized.data() + start, end - start);
        start = end + 1;
        if (part.empty() || part == ".") continue;

        stdfs::path exact = current / stdfs::path(std::string(part));
        std::error_code ec;
        if (stdfs::exists(exact, ec)) {
            current = exact;
            continue;
        }
        const std::string wanted = toLower(part);
        bool found = false;
        for (const auto& entry : stdfs::directory_iterator(current, ec)) {
            if (toLower(entry.path().filename().string()) == wanted) {
                current = entry.path();
                found = true;
                break;
            }
        }
        if (!found) return std::nullopt;
    }
    return current;
}

} // namespace jddvd::fs
