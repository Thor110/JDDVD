#include "core/Log.hpp"

#include <cstdio>
#include <mutex>

namespace jddvd::log {
namespace {
Level g_minLevel = Level::Info;
std::mutex g_mutex;
std::FILE* g_file = nullptr;

const char* tag(Level level) {
    switch (level) {
        case Level::Debug: return "debug";
        case Level::Info:  return "info ";
        case Level::Warn:  return "warn ";
        case Level::Error: return "error";
    }
    return "?";
}
} // namespace

void setMinLevel(Level level) { g_minLevel = level; }

void setFile(const std::filesystem::path& path) {
    std::lock_guard lock(g_mutex);
    if (g_file) std::fclose(g_file);
    g_file = nullptr;
    if (path.empty()) return;
#ifdef _WIN32
    g_file = _wfopen(path.c_str(), L"w");
#else
    g_file = std::fopen(path.c_str(), "w");
#endif
}

void write(Level level, std::string_view message) {
    if (level < g_minLevel) return;
    std::lock_guard lock(g_mutex);
    std::FILE* out = level >= Level::Warn ? stderr : stdout;
    std::fprintf(out, "[%s] %.*s\n", tag(level), static_cast<int>(message.size()), message.data());
    if (g_file) {
        std::fprintf(g_file, "[%s] %.*s\n", tag(level), static_cast<int>(message.size()), message.data());
        std::fflush(g_file);
    }
}

} // namespace jddvd::log
