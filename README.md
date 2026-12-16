# JDDVD

An open-source engine reimplementation for **Judge Dredd: Dredd vs Death**
(Rebellion, 2003), written in C++20 on SDL3 for Windows, macOS and Linux.

**This repository contains no game content.** You need the data files from
your own copy of the game (the GOG release works). The engine reads them at
runtime, the same way OpenMW and OpenRCT2 work. Never commit game files here;
`.gitignore` blocks the common ones.

## Status

Early groundwork. What works today:

| Piece | State |
|---|---|
| CMake + SDL3 + zlib build for Windows, macOS and Linux, with CI | done |
| Finding the game data (`--data`, `$JDDVD_DATA`, `./gamedata`, common install paths) | done |
| `asura-tool`: survey an install, list and extract chunks from Asura containers | done, format **unverified** |
| Fixed 60 Hz simulation with latched input (so a key press can't be lost) | done, placeholder test scene |
| Textures, models, levels, audio, scripting, gameplay | not started |

The game runs on Rebellion's in-house **Asura** engine. Our container parser
follows what modders documented for later Asura games. It has not been checked
against Dredd vs Death files yet. See [docs/FORMATS.md](docs/FORMATS.md).

## Building

You need CMake 3.24 or newer and a C++20 compiler (MSVC 2022, Clang 16+ or
GCC 13+). SDL3 and zlib come from the system if installed; otherwise they are
downloaded and built from pinned tags.

```bash
cmake --preset release
```

```bash
cmake --build --preset release
```

```bash
ctest --preset release
```

Binaries end up in `build/release/bin/`. On Windows with Visual Studio's
multi-config generator they are in `build/release/bin/Release/`.

On Linux, SDL needs the X11, Wayland and audio development headers. The list is
in `.github/workflows/build.yml`. To build only the tools without SDL, use the
`tools-only` preset.

## Getting the game data

- **Windows:** install the GOG version and point the engine at the install
  folder, or let it find a default GOG path.
- **macOS / Linux:** unpack the GOG Windows installer with
  [innoextract](https://constexpr.org/innoextract/):

  ```bash
  innoextract -d gamedata setup_judge_dredd_dredd_vs_death_*.exe
  ```

  Then move the game files so they sit directly inside `./gamedata`, or pass
  `--data <dir>`.

No disc image is needed. The GOG files are what we build against. Retail disc
installs should use the same Asura data, but a disc is never required.

## Running

```bash
./build/release/bin/jddvd --data /path/to/game
```

For now this opens a placeholder test scene that exercises the input and
timing code (A/D move, Space jump).

## Reverse-engineering workflow

```bash
./build/release/bin/asura-tool survey /path/to/game
```

```bash
./build/release/bin/asura-tool scan /path/to/game
```

```bash
./build/release/bin/asura-tool chunks /path/to/game/SomeLevel.asr
```

`survey` lists every file extension and leading magic in the install. `scan`
parses every Asura container and counts the chunk tags it finds. Paste their
output into an issue or chat; this is how we confirm the formats. Do not share
the files themselves.

See [docs/ROADMAP.md](docs/ROADMAP.md) for the plan.
