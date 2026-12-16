#include "core/Log.hpp"

#include <cstdio>
#include <mutex>

namespace jddvd::log {
namespace {
Level g_minLevel = Level::Info;
std::mutex g_mutex;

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

void write(Level level, std::string_view message) {
    if (level < g_minLevel) return;
    std::lock_guard lock(g_mutex);
    std::FILE* out = level >= Level::Warn ? stderr : stdout;
    std::fprintf(out, "[%s] %.*s\n", tag(level), static_cast<int>(message.size()), message.data());
}

} // namespace jddvd::log
