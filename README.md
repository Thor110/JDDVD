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
| `asura-tool`: survey, scan, tags, resources, textures, install | done. Asura containers confirmed on GOG 2.0.0.11. |
| Importing game data from a GOG, Steam or retail folder, or an unpacked disc (`jddvd --install`) | done |
| DDS (DXT1/3/5, RGB) and TGA decoding, texture viewer (`jddvd --view`) | done, confirmed on game data |
| Resource index for every embedded resource (textures, sounds, speech, meshes) | done, confirmed on game data |
| In-engine browser for your textures, sounds, models and level structure (`jddvd --browse`) | done |
| Decoders for texture lists, materials, bone bounds and fonts (TEXT, TXFL, MTRL, HSBB, FONT) | done, confirmed on game data |
| Mesh decoding (skinned, rigid and multi-part), with OBJ export | done, confirmed on game data |
| Textured level mesh (Env) in the browser, with a fly camera | done, confirmed 38/38 on game data and by eye |
| Level structure (EMOD) and collision hulls (SHAP), with OBJ export | done, confirmed on game data (38/38, 811/811) |
| AsuraCmp (Huffman) decompression for `envs/Epilogue.pc` | done, confirmed on game data |
| Fixed 60 Hz simulation with latched input (so a key press can't be lost) | done, placeholder test scene |
| Skeleton decoding (HSKN), including skin records | done, confirmed on game data (469/469) |
| Level ambience: sound emitters (PHON) played through a multi-voice SDL3 mixer | done, confirmed on game data (1,220 emitters) |
| Animation (HCAN): bone tracks, key times, positions and rotations, played on skeletons in the browser | done, confirmed on game data (1801/1801, walk cycle by eye) |
| Bink audio (music, cutscene speech), speech ids and per-level sound mappings | done, confirmed on game data (64/64 Bink files) |
| Player movement: fixed 60 Hz steps, collision with the level, latched jump (walk mode in the browser, P) | first version, needs trying on game data |
| Level entities (ENTI): id, type and placement (position, rotation) | started: placement found by shape, the rest undecoded |
| Front end: title, profiles, main menu, level select, loading screen, options, graphics, controls, key rebinding, pause (text and fonts from your data) | menus, labels and default keys from the game (report 27); saves, credits and multiplayer not yet, see [docs/FRONTEND.md](docs/FRONTEND.md) |
| Bink video, scripting, AI, weapons | not started |

The game runs on Rebellion's in-house **Asura** engine. The container format
has been confirmed against the GOG release. Most chunk types are still being
decoded; see [docs/FORMATS.md](docs/FORMATS.md). What the original executable
does is mapped, area by area, in
[docs/EXECUTABLE_MAP.md](docs/EXECUTABLE_MAP.md).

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

Play a Release build. Visual Studio opening the folder picks the first
preset, Debug; choose "Release" in its configuration list. The drawing and video code is optimised in Debug builds too, but the
rest of the engine is not, and the log's first lines say which build is
running.

On Linux, SDL needs the X11, Wayland and audio development headers. The list is
in `.github/workflows/build.yml`. To build only the tools without SDL, use the
`tools-only` preset.

## Getting the game data

To import from any source you own (installed GOG or Steam copy, retail install
or a mounted disc), run:

```bash
jddvd --install "/path/to/source"
```

This copies only the game data (no executables or store files) into your user
data folder, which the engine then finds automatically. Re-running it resumes
or updates the copy. You can also skip importing and point the engine at a
folder with `--data`.

- **Windows:** the GOG default path `C:\GOG Games\Judge Dredd - Dredd vs Death`
  is found automatically.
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

This starts the game's front end: the title screen, then the profile page
(first run) or the main menu. Arrow keys or the mouse move, Enter selects,
Esc goes back. Single player → Story or Arcade → a chapter and difficulty
loads that level in walk mode; Esc in the level opens the pause menu.
In a level the mouse looks around (it is captured while you play) and the
keys follow your profile's bindings: by default W/S/A/D move and strafe,
Space jumps, the fire button punches (or shoots, once you hold a gun), E challenges ("Freeze!
Judge!"), the action key arrests a perp who has given up, reload reloads and
crouch crouches, with the sensitivity and invert settings from Options →
Controls. The level's characters stand where the game places them, with
their own models; perps who see you turn and shoot, and a health and ammo
display shows how you are doing. The rules and numbers behind that are a
first version of our own, written down in
[docs/GAMEPLAY.md](docs/GAMEPLAY.md) until the original's are traced.
You start with fists only, as in the original. Near a gun the game's
prompts show ("Press action to swap weapon", "Press action to get ammo");
the action key takes it. Two guns can be carried (Weapon 1 and Weapon 2
switch); Melee punches, and so does Fire with no gun. F7 hides or shows the Lawgiver in
your hand, which is drawn small and unposed until its skeleton is used.
On first launch the game runs full screen at your desktop's resolution.
Options → Adjust audio/video sets the resolution (every mode your display
reports, plus the common 16:9, 16:10 and 21:9 sizes that fit your desktop)
and full screen (then Accept changes); Alt+Enter switches full screen at any
time.
Settings and key bindings are saved per profile in your user settings folder
(`--profile-dir <dir>` puts them elsewhere). Without game data it opens a
placeholder test scene (A/D move, Space jump). Other modes:

- `--browse [textures|sounds|models|levels|animations]` steps through every texture,
  sound, model and level in your game data. It opens on Textures unless you
  name a category. Press Tab, or 1 to 4, to switch category; the bar at the
  top shows which one is active. Left/Right step, Up/Down move by 10,
  PgUp/PgDn by 100. Space plays a sound; the Sounds tab also lists the
  Bink music and cutscene speech (`Sounds/**/*.bik`), decoded by the
  engine's own Bink audio decoder. Playing a speech line shows its speech
  id. In model and level modes, T toggles
  the texture, V flips texture V, Y switches the up axis, R toggles spinning,
  W/A/S/D turn the view and +/- zoom. Levels show the textured level mesh
  with its baked lighting; E switches to the untextured structure (EMOD, one
  colour per object) and M tries the level's next texture list. X shows
  the level's environment-effect points (esfx), where it has any (SP_06,
  SP_08, SP_11). B cycles the
  lighting (off, as stored, doubled). With the fly camera or walking, the
  level is drawn by the engine's own depth-buffered renderer, with the
  level's sky box behind it (K hides the sky, F switches to the old
  painter's sort for comparison). H plays the level's ambient sound
  emitters (yellow markers), louder as the camera gets closer. G switches to a fly camera: W/S/A/D
  move, Space/C up and down, I/J/K/L look, Shift for speed; G again returns
  to orbiting. P walks the level as a player (1.8 units tall): W/A/S/D
  move, Shift runs, Space jumps, I/J/K/L look; P again returns to the fly
  camera. The simulation runs in fixed 1/60 s steps whatever the frame
  rate, and a jump press is latched until the next step uses it, which is
  the cure for the original's jump bug. N shows the level's entities
  (ENTI) as cyan markers with a line the way each one faces: all of them,
  then one type at a time. U jumps the camera (or the walking player) to
  the next shown entity, facing its way. Green markers are the level's
  start points (STPS); O jumps to the next one, and walk mode starts on
  start point 0, where the game puts the player. Esc quits.
- Animations (tab 5) play an animation on the skeleton with the same bone
  count from the same file, as lines between joints. Space pauses, `,`/`.`
  step, B shows the bind pose.
- `--select <text>` starts on the first resource whose name contains
  `<text>` (for animations, the HCAN's own name), e.g.
  `jddvd --browse animations --select walter_walk`.
- In the Animations tab, N / P jump to the next or previous animation that
  decodes and has a matching skeleton; `,` and `.` step one frame (1/30 s);
  K cycles the rotation readings (the first, from report 16, is the one
  that fits); V draws the skeleton y-up instead of upright.
- `--keys <keys>` presses those keys once at start, e.g.
  `jddvd --browse levels --keys g --screenshot fly.bmp`. In the front end
  the keys are a script, one per step once each page transition ends:
  `u` `d` `l` `r` arrows, `e` Enter, `x` Esc, `b` Backspace; anything else
  is typed. `jddvd --keys "eddde" --screenshot options.bmp` opens Options.
- `--screenshot <file.bmp>` saves the 10th frame and quits, so you can send a
  picture of what you see (e.g. `jddvd --browse levels --screenshot l.bmp`).
- `--view <file.dds|file.tga>` shows a single image.

## Reverse-engineering workflow

The quickest way to share everything about your install is one command:

```bash
./build/release/bin/asura-tool report /path/to/game report.txt
```

It writes a single text file with file names, sizes, chunk tags and short hex
samples of headers, but never whole game files. Upload that file. Adding
`all` at the end also runs the finished (and slow) animation and audio
sections. The individual commands below are for digging into one thing.

```bash
./build/release/bin/asura-tool survey /path/to/game
```

```bash
./build/release/bin/asura-tool scan /path/to/game
```

```bash
./build/release/bin/asura-tool chunks /path/to/game/SomeLevel.asr
```

```bash
./build/release/bin/asura-tool tags /path/to/game RSCF
```

```bash
./build/release/bin/asura-tool resources /path/to/game/envs/ar_01.pc
```

Other useful commands: `asura-tool list <game dir>` lists every resource,
`asura-tool export <game dir> <out dir>` writes every texture as TGA, every
sound as WAV, every model as OBJ and every level's structure as OBJ
(`levels/<level>.obj`, one object per EMOD object), and `asura-tool validate <game dir>` checks every decoder against
all of the data.

`survey` lists every file extension and leading magic in the install. `scan`
parses every Asura container and counts the chunk tags it finds. `tags` shows
per-tag samples and any file types embedded in the chunks. `resources` tests
the RSCF layout. `texture` decodes a DDS or TGA image. Paste their
output into an issue or chat; this is how we confirm the formats. Do not share
the files themselves.

See [docs/ROADMAP.md](docs/ROADMAP.md) for the plan.

## Third-party code

`src/formats/bink/BinkTables.cpp` holds the Bink video format's constant
tables (Huffman codes, scan orders, dequantisation tables) from FFmpeg 6.1.1
(`libavcodec/binkdata.h`), under the GNU LGPL 2.1 or later, Copyright (C)
2009 Konstantin Shishkov. The file keeps its LGPL notice. Everything else is
our own; no game data or code from the game is included.
