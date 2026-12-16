#include "core/Log.hpp"
#include "engine/Engine.hpp"
#include "engine/GameData.hpp"

#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace {
void usage() {
    std::puts("usage: jddvd [--data <game dir>] [--no-vsync] [--verbose]\n"
              "\n"
              "Requires the data files from your own copy of Judge Dredd: Dredd vs Death.\n"
              "Search order: --data, $JDDVD_DATA, ./gamedata, default install paths.");
}
} // namespace

int main(int argc, char* argv[]) {
    std::optional<std::filesystem::path> dataPath;
    jddvd::EngineConfig config;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--data" && i + 1 < argc) dataPath = argv[++i];
        else if (arg == "--no-vsync") config.vsync = false;
        else if (arg == "--verbose") jddvd::log::setMinLevel(jddvd::log::Level::Debug);
        else if (arg == "--help" || arg == "-h") { usage(); return 0; }
        else { std::fprintf(stderr, "unknown argument: %s\n", arg.c_str()); usage(); return 2; }
    }

    std::vector<std::string> tried;
    auto data = jddvd::locateGameData(dataPath, &tried);
    if (data) {
        jddvd::log::info("game data: {} (via {}, {} Asura files)", data->root.string(), data->source, data->asuraFiles);
    } else {
        jddvd::log::warn("game data not found; looked in:");
        for (const auto& t : tried) jddvd::log::warn("  {}", t);
        jddvd::log::warn("continuing with the placeholder test scene only");
    }

    jddvd::Engine engine(config, std::move(data));
    if (!engine.init()) return 1;
    return engine.run();
}
