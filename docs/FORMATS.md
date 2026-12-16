# File formats

Status key: **confirmed** (checked against real data, version noted),
**hypothesis** (from other Asura games, not yet checked), **unknown**.

Reference install: GOG 2.0.0.11. It holds 261 files (1.4 GiB), 155 of them
Asura containers.

## Install layout (confirmed, GOG 2.0.0.11)

| Path | Contents |
|---|---|
| `Dredd.exe` | Original executable. Behaviour reference only, never loaded. |
| `envs/*.pc` | Levels: 38 Asura containers, about 1.0 GiB. `Epilogue.pc` is the only `AsuraCmp` file. |
| `*.asr` (117 files, e.g. `Fonts/Dreddf24.asr`) | Fonts, shared resources and so on (Asura containers) |
| `FMVs/*.bik`, `Sounds/Music/{Action,Tension}/*.bik`, `Sounds/Spch_En/Cutscene/*.bik` | Bink 1 (`BIKi`) video, music and cutscene speech: 64 files |
| `Graphics/**/*.dds` | 19 DirectDraw surfaces (console, front end) |
| `Graphics/FrontEnd/*.tga` | 2 uncompressed TGA (type 2) |
| `conf/*.cfg*`, `conf/motd.txt` | Plain-text multiplayer configs |
| `save0.dsg` | Save game. Starts `2A 00 00 00 01 01 3F 07`. |
| `binkw32.dll`, `unins*`, `gog*`, `gfw_*` | Third-party libraries and store files, skipped by the installer |

## Asura containers — `src/formats/asura/`

| Magic (8 bytes) | Meaning | Status |
|---|---|---|
| `Asura   ` | Plain chunk container | **confirmed**: all 154 parse cleanly |
| `AsuraZlb` | Header + zlib stream | Supported, but the game has none |
| `AsuraCmp` | Custom compression, only `envs/Epilogue.pc` | **unknown**: `asura-tool info` dumps the header |

Chunk header, 16 bytes, little-endian. **Confirmed.**

| Offset | Type | Field |
|---|---|---|
| 0 | char[4] | tag |
| 4 | u32 | total size, header included |
| 8 | u32 | version |
| 12 | u32 | unknown (flags?) |

A chunk with an all-zero tag or a zero size ends the list.

### Chunk tags (counts confirmed, GOG 2.0.0.11)

Guesses are labelled. `asura-tool tags <dir> <TAG>` shows samples for one tag.

| Tag | Chunks | Files | Guess |
|---|---|---|---|
| `RSCF` | 8805 | 141 | Embedded resource file: name + data. Layout hypothesis in `Resources.hpp`. |
| `RSFL` | 140 | 140 | Resource file list (index of the RSCFs) |
| `TXFL` | 1004 | 131 | Texture file list or entry |
| `TEXT` | 1066 | 131 | Texture (?) |
| `PTXT` / `TTXT` / `HTXT` / `LTXT` | 292 / 23 / 1 / 1 | | Text tables or texture variants (?) |
| `MTRL` | 837 | 125 | Materials |
| `HSKN` / `HSBB` / `HCAN` / `HMPT` | 453 / 453 / 1781 / 287 | | Hierarchical skinned mesh, bounding box, animation(?), mount points |
| `SHAP` / `SHPD` / `SHSN` | 806 / 921 / 19 | | Shapes and shape data |
| `ENTI` | 10059 | 37 | Entities placed in a level |
| `EMOD` | 37 | 37 | Environment (level) model, one per level |
| `NAV1` | 37 | 37 | Navigation mesh |
| `LITE`, `SKYB`, `WTHR`, `MLIN`, `MRVB`, `PHON`, `FNFO`, `esfx`, `plrd` | 37–74 each | 37 | Per-level lighting, sky, weather, ?, reverb, ?, level info, sound effects, player data |
| `CUTS`, `CTAC`, `CTAT`, `CTEV`, `CTTR`, `CRNA` | | 28–30 | Cutscenes: actors, attachments, events, tracks |
| `ATBL` | 274 | 54 | Attribute or animation table |
| `FRAG` | 62 | 16 | Fragments (breakables?) |
| `STPS` | 290 | 36 | Footsteps (?) |
| `SMSG` | 74 | 37 | Script messages |
| `SNDN` | 26 | 13 | Sound names |
| `MTNM` | 12 | 12 | Motion names |
| `FONT` | 2 | 2 | Font definition |
| `PCLT` | 1 | 1 | ? |
| `hobo`, `objs`, `npct` | 22 / 24 / 1 | | ? (lower-case tags) |

## Images — `src/formats/image/`

| Format | Status |
|---|---|
| DDS: DXT1/3/5 and uncompressed RGB(A)/luminance | decoder done, matches the spec. Check with `asura-tool texture` on the 19 game DDS files. |
| TGA: types 2/3/10/11 | decoder done |

## Bink (`.bik`)

Bink 1, the `BIKi` revision. This needs a decoder; the plan is optional FFmpeg
(libavcodec has Bink video and audio) behind a CMake option. The music is Bink
too, so audio playback depends on this.
