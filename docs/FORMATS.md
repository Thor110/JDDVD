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
| `AsuraCmp` | Canonical Huffman, only `envs/Epilogue.pc` | **decoded** on the first 708 bytes of the real file (layout below); full-file check in the next report |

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
| `SHAP` / `SHPD` / `SHSN` | 806 / 921 / 19 | | `SHAP` v0: collision hull for a rigid mesh, keyed by the mesh's hash, ending in the source path. **Exact size on both samples.** Layout below. `SHPD`: u32 mesh hash, u32 0. |
| `ENTI` | 10059 | 37 | Entities placed in a level |
| `EMOD` | 37 | 37 | Level structure: named polygon objects (positions only, so collision/structure, not the textured mesh). **Exact on all 23 complete objects in the sample.** Layout below. |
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
| 0 | 5 | Multi-part mesh | HUD weapons and props. See *Meshes* below (exact size on both samples) |
| 0 | 3 | Speech index | "replaceable sounds from ...en_sound_list_speech.ini": u32 0, u32 count, then count × {u32 sound id, u32 offset, u32 size}. Exact size (16700 = 8 + 1391 × 12). The file the offsets point into is not identified yet. |
| 0 | 0 | Level data ("Env", one per level) | 545,850 bytes in ar_01. Starts u32 93, u32 560, u32 93, then 93 × {u32 count, u32 start, u32 index} (the starts are running sums of the counts). Probably the textured level mesh; the next report dumps 64 KiB. |
| 5 | 0 | "Sound Mappings" | One 24-byte table: u32 0, u32 count 2, then pairs of sound ids |
| 6 | 0 | Container reference | Zero bytes; the name is another container, e.g. `PCChars\x.asr`. Levels list the character packs they need this way. |

A total of 4,233 unique resources, plus 4,572 duplicate copies across levels.

### Meshes (RSCF type 0)

Skinned (id 1). The exact size matches on the sample (vertex and index data
account for every byte):

```
cstring name                // padded to 4 (report 3: 20/141 fit unpadded, the rest need padding)
u32 triangleCount           // = indexCount - 2 (triangle strip)
u32 vertexCount
u32 indexCount
u32 flags
vertex[vertexCount]         // 64 bytes: pos f32x3, normal f32x3, uv f32x2,
                            //           bone indices f32x4, bone weights f32x4
u16 indices[indexCount]     // one triangle strip; repeated indices = restart
```

Rigid (id 2): the same, but a u32 hash replaces the name and vertices are 32
bytes (pos, normal, uv). **806/806 decode**; 243 end exactly, 563 have 8
trailing bytes (the next report dumps one whole). The hash matches a `SHAP`
chunk, which gives the source path, e.g. `objects/weapons/lawgiver_shell.asr`.

Multi-part (id 5). Exact size match on both samples (78,266 and 17,348 bytes):

```
cstring name                // padded to 4
u32 partCount, vertexCount, indexCount
part[partCount]             // {u32 indexCount, indexStart, material, vertexStart, vertexCount}
vertex[vertexCount]         // 32 bytes, as rigid
u16 indices[indexCount]     // the parts' strips end to end, 2 joining indices between parts
```

Each part's indexStart = the previous start + count + 2, and vertexStart is
the running sum of vertexCount. Whether indices are relative to vertexStart
is decided per mesh (the next report counts both cases).

### Collision bodies: EMOD, HSKN v5, SHAP — `src/formats/asura/Collision.cpp`

The shared body (EMOD and HSKN v5):

```
u32 size                    // bytes that follow
u32 unknown                 // 3 in every sample
u32 vertexCount, polyCount
u32 hasExtra                // 0/1
u32 boundsCount             // 1 in every sample
bounds[boundsCount]         // {u16 0, u16 0xFFFF, f32 minX, maxX, minY, maxY, minZ, maxZ, radius}
vec3 vertices[vertexCount]
u16 polygons[polyCount][4]  // winding (fan) order; [3] = 0xFFFF for a triangle
u16 material[polyCount]
u16 extra[polyCount]        // only when hasExtra
// size == 20 + 32*boundsCount + 12*vertexCount + 10*polyCount (+ 2*polyCount)
```

EMOD v6: u32 objectCount, then per object: cstring name (pad 4), f32 pivot[3],
u32 0, u32 1, u32 0, body. The first object in ar_01 has a second name
("DM_Wall" then "Cylinder18"); the decoder accepts that and the report lists
every case.

SHAP v0: u32 meshHash, u32 3, u32 3, u32 vertexCount, u32 polyCount, u32 0,
u32 0, bounds (as above), vertices, polygons (no materials), char path[260].

### Skeletons (HSKN)

v2/v3: u32 0, u32 boneCount, cstring name (pad 4), u32 parent[boneCount]
(Walter: 31 bones; Lawmaster: 17), then per-bone transforms (layout still
open). v5 (816 bytes, 1 bone "credit"): the same header, 7 floats (position and
quaternion?), then the bone name again and a collision body. v4 is different
(it starts with u32 678, u32 27 and a name). The next report dumps 8 KiB of
two per version.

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
u8  symbols[256]            // symbol table, read BACKWARDS
bitstream                   // starts at 0x13C
```

Plain order-0 canonical Huffman, no LZ stage (ratio 0.84). **Decoded on the
real header from report 2:** assign codes shortest-first, ascending, to the
symbol table read from its last byte to its first, with the end symbol (256)
last. Read bits LSB-first from each byte and shift them into the code
MSB-first. The first 708 bytes decode to `Asura   ` + `FNFO` (20 bytes) +
`RSFL` (2652 bytes), with no end symbol mid-stream. The decoder tries this
variant first and keeps the other 15 as a fallback; `asura-tool validate`
reports which one matched.

## Images — `src/formats/image/`

| Format | Status |
|---|---|
| DDS: DXT1/3/5 and uncompressed RGB(A)/luminance | **confirmed**: all 19 loose DDS files decode (DXT1 and 32-bit RGBA) |
| TGA: types 2/3/10/11 | **confirmed**: both loose TGA files decode (type 2, 32bpp) |

## Bink (`.bik`)

Bink 1, the `BIKi` revision. Used for the music (`Sounds/Music/...`) and the
cutscene speech (`Sounds/Spch_En/Cutscene/...`). This needs a decoder; the plan is optional FFmpeg
(libavcodec has Bink video and audio) behind a CMake option. The music is Bink
too, so audio playback depends on this.
