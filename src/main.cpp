#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "engine/Crash.hpp"
#include "engine/Engine.hpp"
#include "engine/GameData.hpp"
#include "formats/image/Image.hpp"
#include "install/Installer.hpp"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace {

void usage() {
    std::puts("usage: jddvd [options]\n"
              "\n"
              "  --data <dir>       use game data from this folder\n"
              "  --install <dir>    import game data from a game folder or disc you own, then exit\n"
              "  --view <file>      show a .dds/.tga image (texture viewer)\n"
              "  --browse [textures|sounds|models|levels|animations]\n"
              "                     browse the textures, sounds, models and level structure in the game data\n"
              "                     (Tab or 1-4 switch between them)\n"
              "  --no-vsync         uncap the render rate (simulation stays at 60 Hz)\n"
              "  --screenshot <f>   save the 10th frame as a .bmp and quit (for bug reports)\n"
              "  --keys <keys>      press these browser keys at start, e.g. --keys g (fly camera);\n"
              "                     in the game: u d l r arrows, e Enter, x Esc, b Backspace, others typed\n"
              "  --select <text>    browser: start on the first resource whose name contains <text>,\n"
              "                     e.g. --browse animations --select walter_walk\n"
              "  --profile-dir <d>  keep player profiles in this folder\n"
              "  --verbose          debug logging\n"
              "\n"
              "Requires the data files from your own copy of Judge Dredd: Dredd vs Death.\n"
              "Search order: --data, $JDDVD_DATA, ./gamedata, installed data, store install paths.");
}

int runInstall(const std::filesystem::path& source) {
    auto info = jddvd::install::inspect(source);
    jddvd::log::info("source: {} - {}", source.string(), info.description);
    if (info.kind != jddvd::install::SourceKind::GameFolder) return 1;

    const auto dest = jddvd::installedDataDir();
    jddvd::log::info("installing to {}", dest.string());
    auto result = jddvd::install::run(info, dest, [](const std::string& rel, std::uint64_t i, std::uint64_t total) {
        std::printf("\r[%llu/%llu] %-70.70s", static_cast<unsigned long long>(i + 1),
                    static_cast<unsigned long long>(total), rel.c_str());
        std::fflush(stdout);
    });
    std::printf("\n");
    jddvd::log::info("copied {} files ({} MiB), {} already present, {} non-data files skipped", result.copied,
                     result.bytes >> 20, result.unchanged, result.skipped);
    for (const auto& e : result.errors) jddvd::log::error("{}", e);
    return result.errors.empty() ? 0 : 1;
}

} // namespace

int main(int argc, char* argv[]) {
#ifdef _WIN32
    // A GUI program has no console; started from a terminal, write to it
    // (--help, --install's progress).
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* f = nullptr;
        (void)freopen_s(&f, "CONOUT$", "w", stdout);
        (void)freopen_s(&f, "CONOUT$", "w", stderr);
    }
#endif
    std::optional<std::filesystem::path> dataPath, installPath, viewPath;
    bool browse = false;
    auto browseMode = jddvd::AssetBrowser::Mode::Textures;
    jddvd::EngineConfig config;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--data" && i + 1 < argc) dataPath = argv[++i];
        else if (arg == "--install" && i + 1 < argc) installPath = argv[++i];
        else if (arg == "--view" && i + 1 < argc) viewPath = argv[++i];
        else if (arg == "--browse") {
            browse = true;
            if (i + 1 < argc) {
                const std::string next = argv[i + 1];
                if (next == "textures") { browseMode = jddvd::AssetBrowser::Mode::Textures; ++i; }
                else if (next == "sounds") { browseMode = jddvd::AssetBrowser::Mode::Sounds; ++i; }
                else if (next == "models") { browseMode = jddvd::AssetBrowser::Mode::Models; ++i; }
                else if (next == "levels") { browseMode = jddvd::AssetBrowser::Mode::Levels; ++i; }
                else if (next == "animations") { browseMode = jddvd::AssetBrowser::Mode::Animations; ++i; }
            }
        }
        else if (arg == "--no-vsync") config.vsync = false;
        else if (arg == "--screenshot" && i + 1 < argc) config.screenshot = argv[++i];
        else if (arg == "--keys" && i + 1 < argc) config.startKeys = argv[++i];
        else if (arg == "--select" && i + 1 < argc) config.startSelect = argv[++i];
        else if (arg == "--profile-dir" && i + 1 < argc) config.profileDir = argv[++i];
        else if (arg == "--verbose") jddvd::log::setMinLevel(jddvd::log::Level::Debug);
        else if (arg == "--help" || arg == "-h") { usage(); return 0; }
        else { std::fprintf(stderr, "unknown argument: %s\n", arg.c_str()); usage(); return 2; }
    }

    // A play log beside the executable (bin/jddvd.log in the build folder):
    // what the level scripts did, for reports.
    if (const char* base = SDL_GetBasePath()) jddvd::log::setFile(std::filesystem::path(reinterpret_cast<const char8_t*>(base)) / "jddvd.log");
    else jddvd::log::setFile("jddvd.log");
    jddvd::crash::install();

    if (installPath) return runInstall(*installPath);

    std::vector<std::string> tried;
    auto data = jddvd::locateGameData(dataPath, &tried);
    if (data) {
        jddvd::log::info("game data: {} (via {}, {} levels)", data->root.string(), data->source, data->levelFiles);
    } else if (!viewPath) {
        jddvd::log::warn("game data not found; looked in:");
        for (const auto& t : tried) jddvd::log::warn("  {}", t);
        jddvd::log::warn("import it with: jddvd --install <your game folder or disc>");
    }

    jddvd::Engine engine(config, std::move(data));
    if (viewPath) {
        auto bytes = jddvd::fs::readFile(*viewPath);
        if (!bytes) { jddvd::log::error("cannot read {}", viewPath->string()); return 1; }
        try {
            engine.setViewImage(jddvd::image::decodeAuto(*bytes), viewPath->filename().string());
        } catch (const std::exception& e) {
            jddvd::log::error("{}: {}", viewPath->string(), e.what());
            return 1;
        }
    }
    if (browse) engine.enableAssetBrowser(browseMode);
    if (!engine.init()) return 1;
    return engine.run();
}
