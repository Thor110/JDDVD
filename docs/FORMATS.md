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
| `RSCF` | 8805 | 141 | **Confirmed** resource file, see below. |
| `RSFL` | 140 | 140 | Export manifest: count, then {name (pad 4), u32, u32, u32}. Fits 136/140; not needed by the engine. |
| `TXFL` | 1004 | 131 | **Confirmed 1004/1004**: u32 count, then count × u32 texture flags |
| `TEXT` | 1066 | 131 | **Confirmed 1066/1066**: u32 count, then count × texture name (pad 4). The names omit the `\graphics` prefix that RSCF names carry. |
| `PTXT` / `TTXT` / `HTXT` / `LTXT` | 292 / 23 / 1 / 1 | | Text tables or texture variants (?) |
| `MTRL` | 837 | 125 | **Confirmed v1 805/805**: u32 count, then count × {u32 slot (= index), u32 flags, u32 0}. v0 (32 chunks, all 12 bytes): count × {slot, flags}. |
| `HSKN` / `HCAN` / `HMPT` | 453 / 1781 / 287 | | Skeleton (v4: u32 ?, u32 bone count, name, then bone data; the bone count matches HSBB), animation(?), mount points. The exporter left stray memory in some records (text fragments with a 2003 timestamp), so a decoder must not rely on padding. |
| `HSBB` | 453 | 131 | **Confirmed 453/453**: name (pad 4), u32 bone count, then per bone {minX, maxX, minY, maxY, minZ, maxZ (f32), u32 flag}. Unused bones store ±1e30. |
| `SHAP` / `SHPD` / `SHSN` | 806 / 921 / 19 | | Shapes and shape data |
| `ENTI` | 10059 | 37 | Entities placed in a level |
| `EMOD` | 37 | 37 | Level geometry. v6: u32 object count, level name (pad 4), then per object a name (pad 4) and a vec3 position; the rest is being decoded. |
| `NAV1` | 37 | 37 | Navigation mesh |
| `LITE`, `SKYB`, `WTHR`, `MLIN`, `MRVB`, `PHON`, `FNFO`, `esfx`, `plrd` | 37–74 each | 37 | Per-level lighting, sky, weather, ?, reverb, ?, level info, sound effects, player data |
| `CUTS`, `CTAC`, `CTAT`, `CTEV`, `CTTR`, `CRNA` | | 28–30 | Cutscenes: actors, attachments, events, tracks |
| `ATBL` | 274 | 54 | Attribute or animation table |
| `FRAG` | 62 | 16 | Fragments (breakables?) |
| `STPS` | 290 | 36 | Footsteps (?) |
| `SMSG` | 74 | 37 | Script messages |
| `SNDN` | 26 | 13 | Sound names |
| `MTNM` | 12 | 12 | Motion names |
| `FONT` | 2 | 2 | **Confirmed** by exact size on both fonts. Layout below. |
| `PCLT` | 1 | 1 | ? |
| `hobo`, `objs`, `npct` | 22 / 24 / 1 | | ? (lower-case tags) |

### RSCF resources (confirmed, GOG 2.0.0.11: 8805/8805 chunks)

```
u32  type
u32  id          // 0 for textures; sequential ids for sounds
u32  dataSize
char name[]      // NUL-terminated, padded to 4 bytes; the padding bytes are NOT zeroed
u8   data[dataSize]
```

| Type | id | What | Notes |
|---|---|---|---|
| 2 | 0 | Texture | **2686/2686 decode.** Always DDS data, even when the name ends `.tga` or `.bmp`. DXT1 and 32-bit RGBA seen. |
| 3 | sequential | Sound | **2701/2701 RIFF WAVE** |
| 0 | 4 | Speech | RIFF WAVE (16-bit mono 16 kHz in the samples). Names end `.wav`. |
| 0 | 1 | Skinned mesh | See *Meshes* below |
| 0 | 2 | Rigid mesh | See *Meshes* below |
| 0 | 5 | ? | Sampled in the next report |
| 5 | 0 | "Sound Mappings" | One 24-byte table: u32 0, u32 count 2, then pairs of sound ids |
| 6 | 0 | Container reference | Zero bytes; the name is another container, e.g. `PCChars\x.asr`. Levels list the character packs they need this way. |

A total of 4,233 unique resources, plus 4,572 duplicate copies across levels.

### Meshes (RSCF type 0)

Skinned (id 1). The exact size matches on the sample (vertex and index data
account for every byte):

```
cstring name                // not padded
u32 triangleCount           // = indexCount - 2 (triangle strip)
u32 vertexCount
u32 indexCount
u32 flags
vertex[vertexCount]         // 64 bytes: pos f32x3, normal f32x3, uv f32x2,
                            //           bone indices f32x4, bone weights f32x4
u16 indices[indexCount]     // one triangle strip; repeated indices = restart
```

Rigid (id 2): the same, but a u32 (name hash?) replaces the name and vertices
are 32 bytes (pos, normal, uv). The one sample has 8 trailing bytes; the next
report dumps a whole rigid mesh and counts the trailing bytes across all of
them.

### FONT (v2, 2916 bytes)

```
char name[100]
f32  lineHeight             // 36 and 40 in the two fonts
u32  pageCount              // 1
char texture[108]           // "\fonts\..._0.tga"; stored as .dds in the RSCF
u16  firstChar, lastChar    // 32..255
u32  textureWidth, textureHeight  // 512 x 512 (the actual DDS is 256 x 256)
glyph[last - first + 1]     // f32 u, f32 v (0..1), f32 width (pixels at 512 scale)
```

The same resource is often stored in several levels. `ResourceIndex` keeps the
first copy and counts the duplicates.

## Save games (`save0.dsg`)

Hypothesis: the file contains the control bindings (save-file format still to decode). From offset 0x18 there is
a run of u32 values that are ASCII key codes (`w`, `a`, `s`, `d`, space, `e`,
`q`, `f`, `r`, digits, tab, escape and so on), mixed with codes from 0x110 to
0x1AF that are probably mouse buttons or special keys. The full file dump is in
the next report.

## AsuraCmp (`envs/Epilogue.pc`) — `src/formats/asura/Cmp.cpp`

```
"AsuraCmp"
u32 compressedSize          // 37235544 = file size - 316, so the data starts at 0x13C
u32 uncompressedSize        // 44159695
u32 counts[11]              // 0,1,0,0,2,3,19,54,111,65,2: Huffman code-length counts
                            // for lengths 1..11. They total 257 symbols, and the
                            // Kraft sum is exactly 1 (a complete code).
u8  symbols[256]            // symbol order; the 257th symbol is the end marker
bitstream                   // starts at 0x13C
```

The compression ratio (0.84) suggests plain order-0 Huffman with no LZ stage.
The bit order is unconfirmed: the decoder tries 8 variants and keeps the one
whose output starts with `Asura   `. The next report shows which variant matches.

## Images — `src/formats/image/`

| Format | Status |
|---|---|
| DDS: DXT1/3/5 and uncompressed RGB(A)/luminance | **confirmed**: all 19 loose DDS files decode (DXT1 and 32-bit RGBA) |
| TGA: types 2/3/10/11 | **confirmed**: both loose TGA files decode (type 2, 32bpp) |

## Bink (`.bik`)

Bink 1, the `BIKi` revision. This needs a decoder; the plan is optional FFmpeg
(libavcodec has Bink video and audio) behind a CMake option. The music is Bink
too, so audio playback depends on this.
