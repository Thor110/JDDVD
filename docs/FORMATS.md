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
| `AsuraCmp` | Canonical Huffman, only `envs/Epilogue.pc` | **confirmed**: the whole file decompresses to 44,159,695 bytes, 528 chunks |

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
| `RSFL` | 140 | 140 | Export manifest: count, then {name (pad 4), u32, u32, u32}; some end in 0xDEADBEEF fill (report 9). Not needed by the engine. |
| `TXFL` | 1004 | 131 | **Confirmed 1004/1004**: u32 count, then count × u32 texture flags |
| `TEXT` | 1066 | 131 | **Confirmed 1066/1066**: u32 count, then count × texture name (pad 4). The names omit the `\graphics` prefix that RSCF names carry. |
| `PTXT` / `TTXT` / `HTXT` / `LTXT` | 292 / 23 / 1 / 1 | `decodePTXT`, `decodeLTXT`, SpriteAtlas | PTXT: named text tables {key = name hash, count, language, name, strings} ("scripted", "tannoy", "control", "names", ...); TTXT: HUD sprite atlases; LTXT: the main string table |
| `MTRL` | 837 | 125 | **Confirmed v1 805/805**: u32 count, then count × {u32 slot (= index), u32 flags, u32 0}. v0 (32 chunks, all 12 bytes): count × {slot, flags}. |
| `HSKN` / `HCAN` / `HMPT` | 453 / 1781 / 287 | | Skeleton (v4: u32 ?, u32 bone count, name, then bone data; the bone count matches HSBB), animation(?), mount points. The exporter left stray memory in some records (text fragments with a 2003 timestamp), so a decoder must not rely on padding. |
| `HSBB` | 453 | 131 | **Confirmed 453/453**: name (pad 4), u32 bone count, then per bone {minX, maxX, minY, maxY, minZ, maxZ (f32), u32 flag}. Unused bones store ±1e30. |
| `SHAP` / `SHPD` / `SHSN` | 806 / 921 / 19 | | `SHAP` v0: collision hull for a rigid mesh, keyed by the mesh's hash, ending in the source path. **Exact size on both samples.** Layout below. `SHPD`: u32 mesh hash, u32 0. |
| `ENTI` | 10059 | 37 | Entities placed in a level |
| `EMOD` | 38 | 38 | Level structure: named polygon objects (positions only, so collision/structure, not the textured mesh). **29/38 levels decode** (3,393 objects); 9 fail part-way, and the next report shows the failing object. Layout below. |
| `NAV1` | 37 | 37 | The AI's navigation graph (see *Navigation* below) |
| `LITE` (see *Level lights*), `SKYB`, `WTHR`, `MLIN` (see *Level visibility*), `MRVB`, `PHON`, `FNFO`, `esfx`, `plrd` | 37–74 each | 37 | Per-level lighting, sky, weather, visibility lists, reverb, ?, level info, sound effects, player data |
| `CUTS`, `CTAC`, `CTAT`, `CTEV`, `CTTR` | | 28–30 | Cutscenes: actors, attachments, events, tracks ([CUTSCENES.md](CUTSCENES.md)) |
| `CRNA` | | 31 | Coronas (light flares), not cutscene data ([CUTSCENES.md](CUTSCENES.md) section 8) |
| `ATBL` | 274 | 54 | Animation tables (see *Animation tables* below) |
| `FRAG` | 62 | 16 | **Confirmed** by exact size: what an object breaks into. u32 key (a SHAP's last word, after its path, names it when the SHAP's flags have bit 4), u32 count, count x {u32 mesh hash, f32 offset[3], u32 flags (1: start at the offset; 2: the replacement model), u32 pieces}. Reader 0x4369B0; docs/SCRIPTING.md 7c |
| `STPS` | 290 | 36 | Footsteps (?) |
| `SMSG` | 74 | 37 | Stored messages (see *Stored messages* below) |
| `objs` | 24 | 4 | Player 1's objectives (`decodeObjectives`, docs/OBJECTIVES.md): owner, node list (kind, id, data), editor names |
| `SNDN` | 26 | 13 | Sound names |
| `MTNM` | 12 | 12 | Motion names |
| `FONT` | 2 | 2 | **Confirmed** by exact size on both fonts. Layout below. |
| `PCLT` | 1 | 1 | Named particle templates (reader 0x4398C0): 16-character names, then 0x48-byte templates ([EFFECTS.md](EFFECTS.md)); not read yet |
| `hobo`, `objs`, `npct` | 22 / 24 / 1 | | ? (lower-case tags) |

### Sky box (SKYB v4) — `decodeSKYB` in `src/formats/asura/Chunks.cpp`

One per level (38/38). Layout from the report 27 hex dumps; the sizes of
ar_01 (304 bytes) and ar_02 (328) match it exactly, and 5 levels carry the
48-byte form with every string empty (no sky).

| Offset | Field |
|---|---|
| 0x00 | f32 r, g, b, 0..255 (255 255 223 on ar_01): probably a sun or fog colour |
| 0x0C | f32, 0..5.4: unknown |
| 0x10 | 6 x cstring padded to 4: face textures, stored in the order dn, rt, bk, lf, ft, up (by their `_dn` .. `_up` suffixes on ar_01; ar_02 uses mega0005, 0000, 0002, 0001, 0003, 0004) |
| … | cstring padded to 4: a .bmp name (`dm_wall_sky.bmp`) |
| … | u32 flag (1 on both samples) |

The engine draws the six faces as a cube around the eye. Which way each face
is turned is a guess (Quake-style naming) until a screenshot from the
original says otherwise. When the level became a mirror in y of the data
(it had been a half turn about x), the faces' z changed sign with it, so the
sky stands where it stood against the level.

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
| 0 | 3 | Speech index | "replaceable sounds from ...en_sound_list_speech.ini": u32 0, u32 count, then count × {u32 sound id, u32 offset, u32 size}. Exact size (16700 = 8 + 1391 × 12). **Confirmed (report 17):** the offsets are absolute file offsets into `Sounds/en_gmsnd.asr` itself and land on the RIFF headers of its speech WAVs (199/199 sampled). |
| 0 | 0 | Level mesh ("Env", one per level) | The textured level geometry. See *Level mesh* below. |
| 5 | 0 | "Sound Mappings" | One per level: u32 0, u32 count, then {from, to} pairs of sound ids (1-5 pairs, report 17). The index lists each with chunk tag `SMAP`, since every level uses the same name. |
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

The bone values are not bone numbers but vertex-shader constant offsets: 3 x
the bone number. The game's skinning shader (its text is in the executable,
listed by the report) does `mov a0.x, v3.x` then `dp4 r1.x, c[a0.x+9], r0`
and the next two rows: each bone matrix is three 4-float rows from c9, and
the vertex's bone value picks the first row. Report 34 agrees on every one
of the 80 skinned models: the largest value is 3 x (bones - 1) (78 with 27
bones, 75 with 26, 66 with 23, 39 with 14). `decodeMesh` divides by 3; the
report's "character animation" section counts any value that is not a
multiple of 3.

Rigid (id 2): the same, but a u32 hash replaces the name and vertices are 32
bytes (pos, normal, uv). **806/806 decode**; 243 end exactly, 563 have 8
trailing bytes. The hash matches a `SHAP`
chunk, which gives the source path, e.g. `objects/weapons/lawgiver_shell.asr`.
From the original's loader (0x483BF0): the four header words are an unknown
word, the vertex count, the index count and the **material**: an entry of
the material table current when the mesh loads (0x4045C0), that is the last
`MTRL` before the mesh in its file. The 8 trailing bytes are read only when
the chunk's version is above 0: a u32 kept with the mesh, then a u32 that,
when not 0, names another resource by hash (0x476210; meaning not traced).

Multi-part (id 5). Exact size match on both samples (78,266 and 17,348 bytes):

```
cstring name                // padded to 4
u32 partCount, vertexCount, indexCount
part[partCount]             // {u32 indexCount, indexStart, material, vertexStart, vertexCount}
vertex[vertexCount]         // 32 bytes, as rigid
u16 indices[indexCount]     // the parts' strips end to end
```

Part i belongs to bone i of the model's skeleton (the HSKN of the same name
in the same file): the original draws the model bone by bone, part i with
bone i's world matrix (0x483570 calls 0x4726D0 for each bone), so a part's
vertices are about its bone. A part with no indices and no vertices is empty
and skipped (particle_bloke has one such part, a placeholder for particles).
A part's material goes through the material table (0x4045C0), as every
mesh's does. The original loads a file in order and each MTRL chunk replaces
that table (0x438F90 → 0x404590), as each TEXT chunk replaces the texture
table (0x43A430 → 0x4067C0): a mesh's materials are entries of the last MTRL
before it, and their texture slots index the last TEXT before that MTRL.

A part's count is its **triangle count** (Direct3D's primitive count), so its
strip has count + 2 indices: each part's indexStart = the previous start +
count + 2, and the total is the last start + count + 2 (HUD_Grenade_Launcher:
counts 2650, 256, 30, 339, 216, 32; starts 0, 2652, 2910, 2942, 3283, 3501;
3535 indices). The level renderer confirms it: it draws each part with
DrawIndexedPrimitive(TRIANGLESTRIP, vertexStart, vertexCount, indexStart,
count). Until this round we read count as the number of indices, which lost
the last two triangles of every part and every two-triangle part (a plain
wall or floor quad) entirely. vertexStart is the running sum of vertexCount. Whether indices are relative to vertexStart
is decided per mesh (the next report counts both cases).

### Collision bodies: EMOD, HSKN v5, SHAP — `src/formats/asura/Collision.cpp`

The shared body (EMOD and HSKN v5). Report 5 showed that the two fields
after the counts give the number of per-polygon arrays, and that there is
always exactly one bounds record; the rule below matches the real Box01 bytes
and the sizes of every previously failing EMOD object we have a sample of:

```
u32 size                    // bytes that follow
u32 unknown                 // 3 in every sample
u32 vertexCount, polyCount
u32 arraysA, arraysB        // per-polygon u16 arrays that follow the polygons
bounds                      // {u16 0, u16 0xFFFF, f32 minX, maxX, minY, maxY, minZ, maxZ, radius}
vec3 vertices[vertexCount]
u16 polygons[polyCount][4]  // winding (fan) order; [3] = 0xFFFF for a triangle
u16 array[arraysA + arraysB][polyCount]  // the first is read as the material
// size == 20 + 32 + 12*vertexCount + 8*polyCount + 2*polyCount*(arraysA + arraysB)
```

EMOD v6: u32 objectCount, cstring levelName (pad 4; "SP_00", "dm_01", ...),
then per object: cstring name (pad 4), f32 pivot[3], u32 a, u32 b, u32 c,
body. In report 4, `a` ranges 0..20 and `c` 0..3; `b` is a bit mask (1, 2,
4, 8, ... 2048). Report 5: 29/38 levels decoded under the old body rule; the
failures fit the rule above. Still open: SP_11 'Plane01' ("index 22605 out of
range").

SHAP v0: u32 meshHash, u32 flags (3 or 7), u32 3, u32 vertexCount, u32
polyCount, u32 hasMaterials, u32 hasExtra, bounds (as above), vertices,
polygons, [u16 per polygon if hasMaterials], [u16 per polygon if hasExtra],
char path[260], [u32 if flags has bit 4: the FRAG key, after the path, docs/SCRIPTING.md 7c]. Confirmed 811/811 in report 5. The
hash matches a rigid mesh's hash.

### Level mesh (RSCF type 0 id 0, "Env") — `src/formats/asura/LevelMesh.cpp`

Worked out from 64 KiB of DM_Block's Env (report 4). The objects chain exactly
as far as the sample goes, and their counts match their parts.

```
u32 objectCount               // = the level's EMOD object count (93 in DM_Block)
u32 partCount                 // 560
u32 groupCount                // = objectCount
group[groupCount]             // {u32 partCount, u32 firstPart, u32 objectIndex}
part[partCount]               // {u32 triangleCount, indexStart, material, vertexStart, vertexCount}
                              //  as multi-part meshes (a strip of triangleCount + 2
                              //  indices); starts restart for each object
per object:
  u32 vertexCount, indexCount // = the last part's start + triangleCount + 2
  vertex[vertexCount]         // 36 bytes: pos f32x3, normal f32x3, u32 colour (B,G,R,A bytes:
                              //  baked lighting), uv f32x2 (tiling: values above 1)
  u16 indices[indexCount]     // strips, local to the object
```

Confirmed 38/38 levels in report 5. Env objects match EMOD objects one to
one, and Env position = EMOD vertex + EMOD pivot (so EMOD vertices are
pivot-relative). Y is up. Material 0xFFFFFFFF means "no material".

Materials: a level file holds the level's own TEXT list (the longest; SP_02:
83 names), its TXFL (one flag word per texture) and then an MTRL with the
level's materials (SP_02: 77), just before the EMOD. Each other TEXT holds a
prop's texture, with its own TXFL and MTRL. The original keeps a "current"
material table that each MTRL chunk replaces, and the Env loader maps each
part's material through it, so a part's material indexes the MTRL before
it: entry = {u32 texture (index in that TEXT list), u32 flags, u32 (v1
only)}. Material flags, from the renderer (Dredd.exe 0x472B00 and 0x476700):

| Bit | Effect |
|---|---|
| 0x1 | a second texture stage (texture op 5; not drawn by us yet), alpha off |
| 0x2 | alpha blending (SRCALPHA, INVSRCALPHA) and the alpha test, reference 10, GREATER |
| neither | opaque: blending and alpha test off, so texture alpha is ignored |

Stage 0 always modulates texture by vertex colour times two (MODULATE2X),
which is the browser's "doubled" lighting. TXFL v1 flags are kept per
texture (bit 0x100 is tested when textures are reloaded); for TXFL v0 the
bits 0x5E87 are also OR'd into the material. The level report lists each
level's TEXT, TXFL and MTRL.

### Skeletons (HSKN) — `src/formats/asura/Skeleton.cpp`

```
u32 0
u32 boneCount
cstring name (pad 4)            // "Walter", "Lawmaster", "credit"
u32 parent[boneCount]           // a tree rooted at bone 0
bone[boneCount]                 // {f32 pos[3], f32 rot[4]}: quaternion x, y, z, w (all unit length)
v2:     boneCount x cstring boneName (pad 4)              // EXACT: Walter, 31 bones, 1604 bytes
v3, v5: boneCount x {cstring boneName (pad 4), body}      // v5 EXACT on "credit"; body = collision body
```

v4 is different (it starts u32 678, u32 27, then a name). The exporter left
stray memory in some v4 records (text with a 2003 timestamp), so a decoder
must not rely on padding there.

Report 8: v2 17/17, v3 18/18, v4 341/341, v5 91/93. The last two ('mall_lock',
'Psi_Cage') end with a bounding box after the last body (minX, maxX, minY,
maxY, minZ, maxZ; report 9), kept in `Skeleton::trailer`. All 469 decode.
Worked out from report 6:

- **The first u32 is a count of skin records**, not a version marker. The
  records follow the name directly, and the skeleton (parents, bones,
  names) follows them (report 7 corrected the offsets):
  - v4, v5: 72 bytes `{f32 vec[6], u16 data[12], u16 bone[4], f32 weight[4]}`
  - v2, v3: 160 bytes `{f32 vec[6], 72 bytes, u32 bone[4], 16 bytes, f32 weight[4], 16 bytes}`

  weight -1 marks an unused slot; the used weights sum to 1. The first
  record's unknown bytes often hold stray exporter text. 678/684 (v4) and
  983 (v5) records leave the same 27-bone skeleton; 821/770 (v2) records
  leave the same 26-bone skeleton with exactly 364 bytes of names.
- **v3 bodies use a second layout** (exact on "Bike Body", 11,064 bytes):
  `{size, 0, nv, np, nVec, arrays}`, then the bounds WITHOUT the u16 pair (7
  floats), vertices, polygons `{a, b, c, material}`, `nVec` vec3 (normals?),
  then `arrays` u16 arrays.
- The tail (names only, or names + bodies) is chosen by which one consumes
  the chunk exactly. A body of size 0 means the bone has none ('obj_root'
  in 'door_button').

## Level lights (`LITE`, version 4) — `src/formats/asura/Lights.cpp`

Read by the original's chunk loader 0x437DB0 (tag 0x4554494C in the
dispatcher 0x438260). One per level; all 38 are v4.

```
u32 count
f32 colourA[3]                 // 0..255 (20, 20, 20 in ar_01)
v>=4: f32 colourB[3], u32 flag
count x 108 bytes:             // v<3: 96-byte records (none shipped)
  +0x00 f32 position[3]        // data space
  +0x0C f32 direction[3]
  +0x18 f32 rgb[3]             // 0..255
  +0x24 f32 intensity
  +0x28 f32 radius
  +0x38 six words              // used when flags bit 5 (spot or box)
  +0x50 u32 flags              // bit 2: lights models
```

ar_01: 37 lights, 32 + 37 x 108 = 4028 bytes (exact). 0x43B5D0 turns every
light with flags bit 2 and a radius into a model light: colour = rgb x
intensity / 255 x 0.5. Per model the strongest three in reach are used
(weight (1 - distance / radius) x (r + g + b), 0x43B880), each as a
direction from the model and a colour scaled by 1 - distance / radius
(0x4726D0); the vertex shader (stored as text in the executable) sums
colour x max(0, normal . direction) with **no ambient term**. Nothing in the
renderer reads the two header colours. Code: game/ModelLighting.

## Level visibility (`MLIN`, version 1) — `src/formats/asura/Visibility.cpp`

The original's loader is 0x4390D0. In our own words:

| Field | Type | Meaning |
|---|---|---|
| count | u32 | number of lists; one per level object |
| then per object: n | u32 | entries in this object's list |
| then n indices | u32 each | other level objects to draw when the camera is in this object |

The loader keeps the lists only when the count equals the level's object
count (SP_02: 535, as its EMOD), and drops negative indices. ar_01 holds
0xE5 lists; its object 0 has none and object 1 has 0x27. Our decoder
refuses another version, lists that run past the end and leftover bytes.

How the lists are used is in docs/EXECUTABLE.md, *The level renderer*. The
report's "visibility" section prints the counts per level against the Env
objects, and SP_00's first objects with their boxes and lists.

## Navigation (`NAV1`, version 8) — `src/formats/asura/Navigation.cpp`

Read by 0x439420 (tag 0x3156414E in the level loader's switch), which
takes versions 4 to 8; the game's 38 chunks are all v8 (one is empty,
16 bytes). In our words:

```
u32 nodeCount, u32 recordCount
nodeCount x 0x24 bytes: f32 x, y, z (data space), f32 radius,
                        u32 0 (pointer), u32 linkCount, u32 0 (pointer),
                        u32 listCount, u32 flags (0xC0000000 seen)
recordCount x 0x14 bytes (meaning not traced)
v8: u32 totalLinks, u32 totalList (the pools the nodes point into)
per node: linkCount x {u16 node, u16 b, u32 c}, listCount x u16
nodeCount > 0: 0x18 bytes, then (nodeCount - 1) x 12 bytes (v7, v8: a
tree over the nodes; v4..v6 store 0x18 + (n - 1) x 0x20, skipped)
```

Versions below 5 have 0x20-byte nodes (no flags) and below 6 links
without b. ar_01's first node sits at (-6.0, -0.48, 25.0) with radius
4.7, 7 links and a list of 129. What b, c, the lists, the flags and the
tree mean is not traced; the report's navigation section shows them per
level and SP_00's graph in full. We use the graph for followers' paths
(game/Navigation.cpp, ours: plain A* over the links).

## FONT (v2, 2916 bytes)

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
cutscene speech (`Sounds/Spch_En/Cutscene/...`), plus `FMVs/rebel.bik`. The
audio has its own decoder (see *Bink audio* below); video has one too (*Bink video* below).

### Animation (HCAN v1) — `src/formats/asura/Animation.cpp`

Confirmed on all 1,801 chunks (reports 9-11) except where marked:

```
u32 boneCount               = the skeleton's (31 for "Walter_Walk")
f32 duration                seconds
f32 a                       0.3..8 when set (blend time?)
f32 turn                    0, pi/2, pi, 3pi/2 (turn animations?)
u32 rotKeyCount, posKeyCount
u32 extraCount              0..11 (2 in a walk cycle: footsteps?)
cstring name (pad 4)
boneCount x entry:
  u32 rotCount, rotStart, posCount, posStart      16 bytes per bone; starts are running sums
  rotCount = 0 marks a static bone (bind pose). Its other three words are
  stale leftovers, not data (report 13: earlier running sums, half-written
  floats), so they are ignored. Reports 11-12 misread them as a 28-byte pose,
  which only worked when two static bones followed each other.
u32 rotation[rotKeyCount]   packed (see below)
u16 time[rotKeyCount]       0..65535 = 0..duration; rises within each bone
f32 position[posKeyCount][3]
extraCount x 12 bytes       open; some animations carry more after it (corpse_still: 4 x bones), counted in the report
```

Report 11: with this layout the times start at 0 and rise in 6,325 of 6,325
multi-key bones, and 139,640 of 139,815 position values are plausible. A
bone's position count is 1 (constant) or equal to its rotation count (the
keys share the time track).

Rotation words (report 16; confirmed by eye on "Walter_Walk" in the
Animations tab: upright, symmetrical, mid-stride): w plus a rotation axis
in spherical coordinates.

```
bits  0-10  w * 1024            0..1024 (w >= 0)
bits 11-19  axis latitude       0..256 = 0..90 degrees toward y
bits 20-28  axis longitude      0..256 = 0..90 degrees from z toward x
bit  29     z negative
bit  30     y negative
bit  31     x negative
axis = (cos lat * sin lon, sin lat, cos lat * cos lon)
(x, y, z) = axis * sqrt(1 - w^2)
```

Evidence: over 400 single-key bones compared with their skeleton's rest
rotation, the fields' largest values are exactly 1024, 256 and 256. Every
identity rotation has w = 1024 with arbitrary axis bits. A Biped pelvis at
rest, (-0.5, 0.5, -0.5, 0.5), is 512 | 100 << 11 | 128 << 20 with bits 29
and 31 (35.26 degrees is asin(1/sqrt 3)). When the latitude is 256 (the y
pole), the longitude varies freely. 223 of the 400 samples match their rest
pose within ~3.6 degrees; the rest are bones posed away from rest. On the
walk cycle, neighbouring keys differ by a mean 1-|dot| of 0.0015 (worst
0.027), against 0.0095 for the best earlier reading. Reports 11-15 tried
offset and sign-magnitude xyz fields, which were wrong. The browser keeps
those readings under K for comparison.

Skeletons are y-down: the head sits at -y from the chest, and the legs at
+y from the pelvis. The Animations tab draws them upright; V flips that.

Levels, props, entity and start-point positions are y-down too. The engine
negates y on load ((x, y, z) to (x, −y, z), a mirror that matches the
original's screen); see "World space" in EXECUTABLE_MAP.md. Before report 28 the levels were drawn upside
down, which is why walls and floors seemed to be missing.

### Bink video (startup movies) — `src/formats/bink/BinkVideo.cpp`

Our own decoder for revision `i`, described in the header in our own words:
per frame a skipped 32-bit word, then luma, Cr and Cb planes (an alpha plane
first when the flags have 0x100000), each in rows of 8 x 8 blocks fed by
nine value "bundles" with 16-symbol Huffman trees, ten block types (skip,
scaled 16 x 16, motion, run, residue, intra DCT, fill, inter DCT, pattern,
raw) and an AAN inverse DCT. Tested on synthetic two-frame files (fill,
pattern, raw, motion, skip, the chroma order and a missing-table error).

The format's constant tables (Huffman code tables 0-15, the run-length
table, the 16 run scan patterns, the DCT scan and the intra/inter
dequantisation tables) are in `src/formats/bink/BinkTables.cpp`, taken with
the user's approval from FFmpeg 6.1.1 (`libavcodec/binkdata.h`, LGPL 2.1 or
later, Copyright (C) 2009 Konstantin Shishkov); that file keeps the LGPL
notice and is the only FFmpeg-derived file. Only the tables were taken: the
decoder is our own.

Details that matter for an exact match (checked against FFmpeg's decoder):
a scaled block type met on an odd row or odd column stands for the second
half of a 16 x 16 block and covers two columns; the intra DCT, the inter DCT
add and the residue add wrap modulo 256 instead of clamping; dequantising
multiplies as unsigned 32-bit and shifts right 11.

Cross-check (scratchpad, not in the repository): a random generator wrote
synthetic BIKi files using every block type, both tree forms, run codes and
fill modes, at sizes that are and are not multiples of 16. `asura-tool
bink-yuv <file> <out.yuv>` and `ffmpeg -f rawvideo -pix_fmt yuv420p` gave
identical bytes for all 68 files. `bink-yuv` stays in the tool for checking
the user's own FMVs the same way.

### Bink audio (music, cutscene speech) — `src/formats/bink/Bink.cpp`

`Sounds/Music/{Action,Tension}/*.bik` and `Sounds/Spch_En/Cutscene/*.bik` are
Bink files ("BIKi"). The decoder is written from the public format
description and checked sample for sample against ffmpeg's decoder on
synthetic Bink files (made-up spectra; RDFT mono and stereo match to 5e-6,
DCT stereo to 1e-4 after a 2/N normalisation), so no game audio was used to
build it.

```
container: "BIK" + version, u32 size-8, frames, largest frame, frames,
  width, height, fps num, fps den, video flags, audio tracks;
  per track: u32 max decoded size; per track: u16 rate, u16 flags
  (0x1000 DCT, 0x2000 stereo, 0x4000 16-bit); per track: u32 id;
  (frames+1) x u32 offsets, bit 0 = keyframe
frame: per audio track {u32 size, packet}, then video
packet: u32 decoded size, then blocks (each aligned to 32 bits)
block, per channel: 2 floats (5-bit exponent, 23-bit mantissa, sign),
  8-bit quantizer per band (Bark-like band edges), then groups of 8
  coefficients (or a run of 8 x {2..64}) with a 4-bit width and a sign
  bit per non-zero value; inverse real DFT (or DCT-III); blocks
  cross-fade over frameLength/16 samples. Bits LSB first.
RDFT stereo is coded as one interleaved stream at twice the rate.
```

**Confirmed on game data (report 17):** all 64 files decode every packet
(115,918 packets, 0 failed), and each track's length matches its video's.
Music is 44.1 kHz stereo, DCT (flags 0x7000) except `lawgiver.bik` and
`concrete.bik` (RDFT, 0xE000); `CS03_1.bik` is 48 kHz. The music files carry
a 4x4 placeholder video at 15 fps; `FMVs/rebel.bik` is 640x480 at 25 fps.
Decoded peaks reach 1.1-1.6 (the cutscenes most), which is ordinary Bink
overshoot, so the output is clamped to +-1 before playback.

Report 17 first stalled here: the DCT-III was a direct O(N^2) sum with a
cos() per term (minutes per track); it is now a 2N-point FFT, still matching
ffmpeg to 1e-4. The report now parses every packet (bits only) and prints a
line per file only on failure. The browser's Sounds tab lists the Bink files
with the embedded WAVs; Space plays one.

### Speech list, sound mappings, esfx, MRVB — `src/formats/asura/Sound.cpp`

```
speech list (RSCF type 0 id 3, en_sound_list_speech.ini):
  u32 0, u32 count (1391), count x {u32 id, u32 offset, u32 size}
sound mappings (RSCF type 5): u32 0, u32 count, count x {u32 from, u32 to}
esfx v2: u32 type, f32 size                                   (0, 0.2)
esfx v3: u32 type, f32 size, f32 colour[3], f32 param         (0, 0.2, 0 0 0, 24)
  type 6 adds: u32 pointCount, u32 objectCount (= EMOD objects),
  pointCount x f32[4] (x, y, z, w), u32 start[objectCount], u32 end[objectCount]
MRVB v0: u32 count (0 or the EMOD object count), u32 ?,
  count x i32 (-1 or 0..6), one per level object
```

The speech offsets are absolute offsets into the speech list's own
container, `Sounds/en_gmsnd.asr` (report 17), where they land on the RIFF
headers of the speech WAVs (RSCF type 0 id 4). `SoundBank`
(`src/formats/asura/SoundBank.cpp`) turns each entry into a resource for that
byte range, so speech is playable by id; the browser shows the id when it
plays one ("playing speech id 10007").

Speech is confirmed on the game data (report 18): all 1,391 ids resolve to
WAV data (16-bit mono PCM, 16 kHz for 1,353 and 22.05 kHz for 38), and 1,329
of them start where an indexed resource does, which gives their names
(`...\dialogue\street_judge_male\street_judge_male_spottedplayer3.wav`,
`...\scripted\07_hospital\...`). Every WAV in the game is plain PCM
(format 1), 5-44.1 kHz, mono, mostly 16-bit; 993 carry trailing bytes after
the RIFF chunk (resource size > RIFF size + 8).

Sound mappings, per level (report 17): `6149->6107` and `6150->6108` in most
levels; others such as `6993->10991`, `10962->6992`, `7044->7043`, and
`501->15` in SP_04. The same pairs appear both ways in different levels
(ar_01 `6993->10991`, SP_08 `10991->6993`), so `SoundBank` applies one
redirect and does not follow chains. Level ambience now resolves emitter
sound ids through the level's mappings and then its SNDN names, falling
back to speech ids.

**Mapping ids are type 3 sound ids (report 19).** Every mapping id but
three (6973, 7044, 7058) is the id of a type 3 sound resource: 6107 and
6149 are both `lawbringer_load_shell.wav`, 6992/6993 and 10962/10991 are
`undead_burn_01/02`, 11280/11309 `hologram_hurt`, 501/502 door loop/end
sounds. Report 20 resolved every pair: in almost all of them both ids name
the same file (6149 and 6107 are both `lawbringer_load_shell.wav`; 10991 and
6993 both `undead_burn_02.wav`), and the source id is not in the level's
own container while the target is. So a mapping is an alias: a sound that
other code asks for by a global id is played from the copy this level
loaded under its own id. Two are real substitutes: SP_04 plays
`big_door_loop` for `door_016_loop` (501->15), and SP_08 plays its local
id 4 for `door_016_end` (502). Type 3 ids run 1..11310
(429 distinct), and the low ids name different files in different
containers (4 is a metal creak in DM_Block and a drip in DM_Wall), so ids
are looked up in the level's own container first, then anywhere. The
index keeps every type 3 sound, duplicates included (chunk tag `SND3`).
Level ambience (PHON) uses its own small ids and no mappings: the
level's SNDN names where it has them (14 levels), else the level's own
type 3 sound with that id. Report 21 confirmed this on 36 of 38 levels;
every emitter resolves except 21 of 43 in Epilogue and all 7 in basement.
Report 22: those ids are not among the level's own sounds (basement has
only 4070-4073 and 6110-6123), and elsewhere they name unrelated files
(DM_Block creaks and fire), so those emitters have no sound loaded and stay
silent. Where a level has both,
SNDN and the type 3 id agree on every emitter.

**Music (report 19):** no data file names the music. The executable holds
`sounds\music\` and the list `action\breakbt1.wav` ... `action\militar2.wav`,
`tension\ambient1.wav` ... `tension\theme1.wav` (names end `.wav`, the files
are `.bik`): an action set and a tension set, so the game picks music by
mood. Videos are `FMVs//%s.bik`. Cutscene audio is named in the CUTS v11
chunks (`sounds\cutscene\cs01_1.wav` in SP_01, ... `cs12_1.wav` in
Epilogue), played from `Sounds/Spch_En/Cutscene/CS01_1.bik`, so the
language folder is chosen at load time.

esfx (report 18) looks like a visual environment effect rather than audio.
Most levels hold type 0 (size 0.2, colour 0, param 24); SP_03 type 1;
DM_Guns type 2 (size 0.02, white). SP_06, SP_08 and SP_11 hold type 6 with
placed points: 17,489, 2,387 and 9,242 of them, with 696, 176 and 91
{first, end} pairs; the sizes fit exactly. The pair counts equal those
levels' EMOD object counts (report 19), the firsts rise, and the largest
end equals the point count, so each level object owns the points
[first, end). **Not confirmed (report 20):** the ranges do cover every
point, but only 622 of SP_06's 17,489 points lie inside their range's
object box, so the pairing is something else. Report 21: 17,483 of the
17,489 points lie inside some object's box, and pair i's points lie in
object 2i (SP_06: 1->2, 2->4, 4->8, 7->14, 30->60, 59->118; SP_08 and
SP_11 the same). **Confirmed (report 22):** the 2N words are two arrays,
all the starts then all the ends, and object k owns points
[start[k], end[k]). Under that reading 13,113 of SP_06's points, 1,645 of
SP_08's and 8,676 of SP_11's lie in their own object's box (75%, 69%,
94%; the rest sit just outside, on edges), against 1-7% for the pair
reading. Empty objects have start = end (often 0, 0). The points sit on floors, and their colours are
(0.7, 0.5, 0.3), (0.5, 0.45, 0.28) and (1, 0.85, 0.7), so dust, litter or
debris seems likely. w spans about +-144 (an angle?). The browser draws
the points in the Levels tab (X); report 20 checks that each object's
points lie inside that object.

MRVB: 37 levels hold `0 0`. SP_02 holds 535 then 0, then 535 values of -1
or 0..6. Its EMOD has 535 objects (as does its MLIN), so MRVB gives one
value per level object, -1 for none (420 objects). Report 20 confirmed
rooms: value 1 has `cell_control_room_03`, `stairway_bays_1`, `balcony_1`;
value 2 `pipe_room03`; value 3 `cells_09`, `cells_12`; value 5 `gate07`,
`cell entrance01`, `sec_office02`. So MRVB is a reverb preset (0..6) per
room-sized level object.

### Level sounds (SNDN v1, PHON v6) — `src/formats/asura/Sound.cpp`

```
SNDN: u32 count, count x {u32 id, cstring path (pad 4)}   "sounds\environments\...\x.wav"
PHON: u32 count, count x 84 bytes:                       ambient emitters placed in the level
  u32 soundId (SNDN id), f32 position[3], f32 minDistance, maxDistance,
  f32 intervalMin, intervalMax, startDelay, f32 volume[2] (min, max),
  f32 pitch[2] (min, max), u32 flags, f32 boxInner[3], boxOuter[3],
  u32 uniqueId (100000 + index)
```

The loader (0x439B00, all 38 levels hold v6; v4 records are 0x38 bytes and
v5 0x50, with defaults for what they lack) keeps only bits 0-4 of the flags
word; the data has leftovers in the high bytes (0x41000011 in ar_01):

| bit | meaning (from the code that reads it) |
|---|---|
| 0 | repeat |
| 1 | panned by direction (0x428C90) |
| 2 | box fall-off: per axis between boxInner and boxOuter, the smallest of the three (0x4280A0); its range is the length of boxOuter |
| 3 | occlusion: 1.0 when the listener can see it, 0.2 when not (0x428B80) |
| 4 | starts on (a v6 field; earlier versions start every emitter on). Ambient switches (ENTI 14) turn it on and off |

Every frame (0x427480) an emitter that is on and within range of the
listener holds a voice; out of range or off, it lets the voice go. While it
holds one and nothing sounds: without repeat it waits startDelay +
intervalMin seconds (counting only while held), plays once and never again;
with repeat and intervalMax > 0 it plays one sound after each random wait in
[intervalMin, intervalMax]; with repeat and intervalMax = 0 it loops. Volume
and pitch are picked at random in their ranges when the voice is taken and
before each timed sound. The gain is 1 inside minDistance, falling linearly
to 0 at maxDistance (0x428C90). Ours: `game/Ambience.cpp`; panning and the
occlusion test are not done.

```
Both fit the report-9 samples exactly (16 emitters x 84 + 4 = 1,348 bytes).

### Entities and player data (ENTI v0, plrd v3) — `src/formats/asura/Entity.cpp`

**Item spawners (ENTI 0x801C, 68 bytes, 332 records in 24 files).** Built
by 0x4DA960 (vtable 0x5F0C08) on the placed-object base 0x455740. After the
id and type word: the item block (0x4520E0: u32 version 0..2, u32 item
kind, one or two words), then u32 1, a word (a hash in two of SP_00's, a
leftover in the third), u32 0, u32 0, u32 1, u32 0, a word, f32 1.0, u32 0
(none identified), and the position (data space) in the last 12 bytes.
The kinds are the pickups' (ENTI 8): SP_00's three stand by the weapon
table's markers with kinds 1, 3 and 8, the Lawgiver, shotgun and Law Rod
the tannoys name. Lists 87 and 90 send message 3 to the shotgun and Law
Rod spawners as they open those stages of the range; nothing sends one to
the Lawgiver spawner (engine use: docs/SCRIPTING.md 5b).

ENTI holds one entity per chunk: 10,890 chunks in 40 files, including the
two save games (report 23).

```
u32 uniqueId   100001.. (4 chunks below 100000, 27 at 200000..)
u16 type       0x0001..0x001C and 0x8000..0x801F
u16 flags      0 in most (report 24 showed types like 0xC2298001: type 0x8001)
...            type-specific
```

Many types carry the same placement block, at an offset that depends on the
type (in saves it starts 3, 999 instead, so the decoder keys on the 6):

```
u32 2, u32 0x0012F7xx (a stack address left in the file), u32 6,
f32 position[3], f32 rotation[4] (x, y, z, w; unit length, mostly yaw only),
f32 value (100.0 in most, 5.0 in some)
```

Seen in types 0x6, 0x7, 0x8, 0x13, 0x15, 0x8001, 0x8004, 0x8009, 0x8010,
0x8016 and others. Names appear in some: 0x8001 "Hostage_CasualFemale"
(characters, 712..9,916 bytes), 0x800E "VampireM_SeekPlayer" (AI),
0x801F "HoodF_Stumpgun_Arcade" (spawn lists in the arcade levels). 0x16 (60..64 bytes)
holds two points, a box (a trigger volume?). 0x8000 and 0x8006 appear once
in each save game and in no level: probably the live player and the game
state (report 24: no player position in them). 0x8005 (64..236 bytes) names
AI spawn groups ("Hoods_subway", "Zombies", ...) with a box. 0x801C (68
bytes) is the item spawner: see *Item spawners* below.

Every placed object ends in the same 40-byte tail, which opens with a
32-bit **model hash**: the hash a rigid mesh (RSCF type 0 id 2) starts with,
the one its SHAP chunk names by source path.

```
u32 model hash, 0, 0, 0, 1, 0xFFFFFFFF, 64 or 65, 2, 0, 0
```

The round 29 report found the hash at (chunk size - 40) for every type
that has one: props (type 7, sizes 104..152), type 8, type 0x13 (233
placed, the likely doors and movers), 0x15, 0x17, 0x8004 and 0x8009. Only
for the shortest props is that the word right after the placement value,
which is where the decoder used to read it, so most doors and other
objects were missed. The decoder takes the hash only when the tail's 1 and
0xFFFFFFFF are in place. The three words after the hash (0x4513B0 keeps
them) are 0 for props; an animated object (the ENTI 0x17 buttons) holds
the name hash (`textHash`) of its multi-part model and of its starting
clip there, and a word not yet identified (SCRIPTING.md 5b).

**Lifts (type 0x15).** After the id and type word: u32 0 (the lift's own
word), then the path follower read by 0x450910: u32 version (2), u32 stop
count, f32 speed (units a second), u32 flags (1 enabled, 2 moving, 4 back
and forth), u32 target stop, f32 position (a stop index), f32 previous
position, f32 timer, three u32 sound ids, then count × three f32 stops in
data space. Version 1 has eight words (no previous position or timer). The
object block, the placement (at the path's point) and the model tail
follow. Decoded by `decodeENTI` (`lift`); details in SCRIPTING.md 5a.

**Music cues (type 0x18, 32 bytes).** Built by the executable at
0x447930. After the id and type word: u32 base version (2), u32 starts
enabled (1), u32 version (1), u32 track, f32 fade in seconds, u32 loop
(only when the version is above 0; else loop is on). A cue plays its track
when it gets message 5 while enabled (EXECUTABLE_MAP.md, Music). Decoded
by `decodeENTI` (`musicCue`); the report lists all 106.

**Movers (type 0x13).** Doors and lifts. After the header the record holds
the words 1, 0 or 1, the version (4), then from +20 the start position (3
floats, equal to the placement), from +32 the end position, at +44 the time
for a full trip, at +48 flags (masked with 0x3F), nine sound ids, the linked
movers (u32 count and ids) and the portals (u32 count and ids). Then come
the object flags (reader 0x4B7510): a u32 count and, when it is 1 or more, a
flags word whose bit 0 lets the player use the door (with that bit an
11-word block follows). Then the placement block. The level script sets
movers going (docs/SCRIPTING.md section 5).

**Type 0x8016** (263 placed) was taken for pickups. It is the tannoy:
version 3 or 4, a line (51..334: speech 22000 + line, "tannoy" string
line), two pairs of floats such as 15/45 and 15/25 or 999/999, then a
flags word whose low four bits count (the rest is stale memory). See
docs/SCRIPTING.md 7a and formats/asura/Tannoy.hpp.

The browser draws every placed entity whose hash finds a mesh, preferring
the copy in the level's own file (the resource index lists every rigid mesh
with tag "RIGD", duplicates included). Its texture is its material (the
header's fourth word) in the last `MTRL` before the mesh, whose slot names an
entry of the last `TEXT` before that `MTRL`: each `MTRL` resolves its slots
through the texture table when it loads (0x438F90 via 0x406800). Earlier
we took the front name of the `TEXT` just before the mesh, which left every
mesh stored after an empty `TEXT` untextured (the tutorial's computers).

### Mount points (HMPT v1) — not decoded yet

Read from the hex of `PCChars/Lawgiver.asr` in the round 30 report, not yet
checked against other files. A u32 count (11 in HUD_Lawgiver), then that
many records:

```
char name[]      nul-terminated, padded to a multiple of 4 bytes
f32  position[3]
f32  rotation[9] a 3x3 matrix
u32  ?           0 in every record seen: perhaps the bone it hangs from
```

HUD_Lawgiver's points are the model itself, "Muzzle" (where shots and the
flash start; the original asks for it by name), "eject" (spent cases) and
"LBarrel01".."RBarrel0n". The same file's HSKN v4 names the skeleton
"HUD_Lawgiver" (9 bones, the first "Box01").

### NPC templates (npct v2) — `src/formats/asura/Npc.cpp`

One chunk, in `Misc/NPCTemps.asr` (57,804 bytes): u32 count (289), then
count × 200-byte records. Each starts with a 32-byte name, the name a
character entity (ENTI 0x8001) carries, such as `BusinessF_Unarmed_Demonstrate`:
character, weapon and behaviour joined by underscores.

```
char name[32]
u32  character   index into the executable's table of character names;
                 the model is PCChars/<name>.asr (13 = business_female)
u32  +0x24       1..33; not known yet
f32  +0x28       health: civilians 30, menial bots 5, hoods 20, undead
                 40, cult guards 50, judges 100, Judge Mortis and the
                 Tek Judge 200, Judge Fear 800 (the round 29 report)
...              undecoded
```

The original copies version 2 records as they are; its loader also accepts
version 0 (20-byte records: 16-byte name, u32) and version 1 (192 bytes).
The table of character names is listed in `src/game/CharacterNames.hpp`, in
the reverse of the strings' order in the executable. The report's
"character name table" section reads the table itself to confirm it.

### Character AI block (ENTI 0x8001) — `src/formats/asura/CharacterAi.cpp`

A character record holds, after its id, type, version 10, the 32-byte NPC
template name, a box of six floats and two words (the second 4), the AI
block that 0x549380 reads: version 11 or 12, a gate word, 62 words of
fields, a list of words, a list of points, the starting orders ({u32 type,
data}, the last one read on top) and more lists; the record ends in the
usual 76-byte placement. The header comment in CharacterAi.hpp and
docs/SCRIPTING.md section 6a give the details and what is still unknown
(each order type's data, from its reader; most carry none, and orders 11
and 28 hold routes of level points).

The words just before the placement are the character's own (ours: read
from the report's 128 SP_00/SP_01 records, which all fit; the reader is
not in the export; `decodeCharacterTail`):

```
u32 lists[4]   message lists sent on events, 0xFFFF none: [2] on death
               (inferred: vampires, the hostage Tek Judge), [3] on arrest
               (inferred: the serving droid's list 57, graffiti artists)
u32 6, u32 class (the template's word at +24), u32 character (model
number), u32 0, 0, 0, f32 health, u32, f32 2.5, u32 0
u32 n, n x {u32 crime, u32 count}   the perp's own charges
u32 0, u32 2, u32
```

### Glass panes (ENTI type 6) — `src/formats/asura/Entity.cpp`

345 records in 16 files (SP_00 has the training course's panes, named
`\environments\training\traingingglass.tga`). The reader is a virtual
call not in the export; the layout below is read from the data and
checked on two samples (SP_00 100204, ar_02 100019):

| Offset | Field |
|---|---|
| 0 | id, type word (6 in the low half) |
| 8 | u32 0, u32 4 |
| 16 | f32 width, f32 height |
| 24 | 3x3 matrix, row by row: column 0 runs along the width, column 1 along the height |
| 60 | f32 corner[3] (data space) |
| 72 | u32 colour, 0xAARRGGBB (SP_00: 0x80AFAFFF) |
| 76 | f32[8], 0 1 0 1 0 0 1 1 in every sample (ours: u range, v range) |
| 108 | u32 1, then the texture path, zero-ended and padded |
| end | u32 1, 0, 0, the 76-byte placement (its position is the pane's middle: corner + width/2 column 0 + height/2 column 1) |

The engine draws each pane as a two-sided quad with the texture tinted by
the colour and blended by its alpha, and adds it to the collision.

### Start points (STPS v3) — `src/formats/asura/Entity.cpp`

291 chunks in 37 levels, 56 bytes each:

```
f32 rotation[9]   3x3 matrix, rows; yaw only (middle row about 0, 1, 0)
f32 position[3]
u32 index         0..30
u32 team          0 in every level seen
```

The facing is yaw = atan2(m[2], m[8]) (the third column's x and z). That is
how the game turns the matrix into angles; an earlier version of this page
and the browser used m[6], which mirrored the facing.

Story levels hold exactly two start points, index 0 and 1, side by side:
one for each co-op player. Deathmatch and arcade levels hold up to 31. When
it spawns a player the game picks one at random among the start points
whose team matches the player's (always 0 in single player). With two
neighbouring points that comes to the same place in practice. Unused
table slots sit 0.2 below the origin.

Walk mode starts on index 0; O in the Levels tab steps through them.

`plrd` is 28..56 bytes, two per level (player 0 and 1), read by 0x551ED0
into the player table at 0x67D3A0 (11 words per player; defaults set by
0x4ABA90). Checked against all 76 chunks of report 38:

```
f32 health          (flag 0x1; default 100)
f32 meter           (flag 0x2; the HUD's 0..25 meter, player +0x54; default 25)
u32 lives           (flag 0x4; player +0x5C; default 0)
u32 weapon count
u32 player index    (0 or 1)
u32 flags
if flags & 0x8:  count x {u32 weapon id (3 = none), u32 rounds in the clip, u32 spare clips}
if flags & 0x10: u32 (table +0x24; default 3, 0 in SP_00 and SP_11; not identified)
if flags & 0x20: u32 (table +0x28; varies in the arena levels; not identified)
```

The default weapons are {4, 64, 5} (a Lawgiver) and {3, 0, 0}. The
player constructor (0x4ABD80) gives slot i its weapon with clip size x
spare clips rounds besides (the clip size is a data word per weapon,
0x4EEF60). SP_00 starts with no weapon ({3, 0, 5}); the other story
levels with the Lawgiver. Decoded by `asura::decodePLRD`.

### Pickups (ENTI 8)

Built by 0x4B62A0 (class 0x4B5F80, 0xEC bytes on the placed-object base);
its reader (0x4B6320) starts at byte 8: u32 version; version 3: i32
rounds, u32 (999 in every sample; not identified); version 2: i32 rounds;
versions 0 and 1: none (the gun's clip size). Then the item block
(0x4520E0): u32 version 0..2, u32 item kind, then one or two more words
(two hashes in ar_01; not identified); then the object flags and the
placement. Kinds 1, 2, 3, 5, 6, 7, 8, 12 and 18 are the Lawgiver, pistol,
Judge shotgun, grenade launcher, Spit Gun, Las Rifle, Law Rod, Stump Gun
and Las Pistol (weapon ids 4, 10, 11, 17, 14, 15, 12, 16, 22); others map
to 3, no gun. The model block names a multi-part model (ar_01's Law Rod:
"Law_Rod" with Standard_Rest_Anim).


## Stored messages (`SMSG`, version 2)

Decoded by `asura::decodeSMSG`; checked on every sampled chunk of report 31.

```
u32 listCount, u32 flag (0 or 1, meaning unknown)
listCount x u8           messages in each list
per message, list by list:
  u16 id, u16 payload size, u32 target entity id, payload
```

Ids seen: 3, 4, 5 and 0x0D (no payload or 4 bytes), and with bit 0x8000
0x8002 (8 bytes), 0x8007 (none) and 0x8014 (20 bytes). Targets are entity
ids (100000 and up) or 1000, which looks like the level itself. In memory
the game keeps messages in another layout (`FUN_0043cf00` reads the size
from byte +8). Which entity sends which list, and when, is not traced.

## Animation tables (`ATBL`, version 3)

Decoded by `asura::decodeATBL`; report 32 decodes all 274.

```
u32 rows, u32 columns
strings, NUL-terminated, each padded to 4 bytes:
  master table: set ("Athletic_f"), "Master", stance
  slave table:  set ("business_female"), "Slave", master set ("Normal_f"), stance
  then rows x columns clip names, row by row
  ("NA" = none; in a slave table "0" = the master's clip)
```

Some tables are only the 8-byte size (Serving_Bot). Master tables live in
the animation set files (PCChars/Athletic_f.asr, Normal_m.asr, ...), seven
per set: HANDS EMPTY and AIM / NEUTRAL for ONE HANDED WEAPON, SHOTGUN and
TWO HANDED WEAPON (clip suffixes _ohwa, _sa, _sn, _thwa, _thwn). Slave
tables live in each character's model file and override a few cells
(smoking, talk). The first-person arms use LEFT ARM, RIGHT ARM and WEAPON
(14 x 23; rows are actions, columns HUD weapon ids; the game numbers the
stances RIGHT ARM 0, LEFT ARM 1, WEAPON 2, docs/HUD.md section 4). Small masters (Walter 8 x 2, vampire_m 15 x 9) have their own
row layouts.

In the full 46 x 12 masters column 0 is the movement: 0 stand, 1 walk,
2 walkback, 3 run, 4 runback, 5 sprint, 6 runleft, 7 runright, 8-9 dodge,
10 crouch, 11 crouch_fidget, 12-15 crouchwalk, 16 jump_air, 17 tumble,
18 crumple, 19 death, 20 taunt, 21 surrender, 22 surrenderd,
23 surrender_fidget, 24-29 scuttle and diagonals, 30-34 hurt, 35 arrest,
36 arrested, 37 arrest_fidget, 38.. chat. Columns layer on it: 1 Fettle,
2 draw, 3 holster, 4 shoot, 5 throwgrenade, 6 reload, 7 fidget,
8 shot_torso, 9 melee, 11 onfire.
