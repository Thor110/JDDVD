#include "formats/DataSurvey.hpp"

#include "core/FileSystem.hpp"
#include "formats/asura/AsuraArchive.hpp"

#include <format>
#include <algorithm>

namespace jddvd::survey {

std::string describeMagic(const std::vector<std::byte>& prefix) {
    if (prefix.empty()) return "(empty)";
    const std::size_t n = std::min<std::size_t>(prefix.size(), 8);
    bool printable = n >= 4;
    for (std::size_t i = 0; i < n && printable; ++i) {
        auto c = std::to_integer<unsigned char>(prefix[i]);
        printable = c >= 0x20 && c < 0x7F;
    }
    std::string out;
    if (printable) {
        for (std::size_t i = 0; i < n; ++i) out += static_cast<char>(prefix[i]);
        return out;
    }
    out = "hex:";
    for (std::size_t i = 0; i < n; ++i) out += std::format("{:02X}", std::to_integer<unsigned>(prefix[i]));
    return out;
}

Report run(const std::filesystem::path& root, std::uint64_t maxFiles) {
    Report report;
    std::error_code ec;
    auto add = [](Bucket& b, std::uint64_t size, const std::string& rel) {
        ++b.files;
        b.bytes += size;
        if (b.examples.size() < 3) b.examples.push_back(rel);
    };
    for (auto it = std::filesystem::recursive_directory_iterator(
             root, std::filesystem::directory_options::skip_permission_denied, ec);
         it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) continue;
        if (maxFiles && report.totalFiles >= maxFiles) break;

        const auto& path = it->path();
        const std::uint64_t size = it->file_size(ec);
        const std::string rel = std::filesystem::relative(path, root, ec).generic_string();
        std::string ext = fs::toLower(path.extension().string());
        if (ext.empty()) ext = "(none)";

        auto prefix = fs::readFilePrefix(path, 8).value_or(std::vector<std::byte>{});
        if (asura::detect(prefix) != asura::ContainerKind::Unknown) ++report.asuraFiles;

        ++report.totalFiles;
        report.totalBytes += size;
        add(report.byExtension[ext], size, rel);
        add(report.byMagic[describeMagic(prefix)], size, rel);
    }
    return report;
}

} // namespace jddvd::survey
