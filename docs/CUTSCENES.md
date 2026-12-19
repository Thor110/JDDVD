# Cutscenes: chunks and playback

Source: behaviour read from the Ghidra export of Dredd.exe, checked byte-for-byte
against real chunks from ar_03.pc (dumps in the upload reports). Written in my own
words. **[C]** = confirmed against real bytes, **[R]** = read directly from the reader
code, **[I]** = inferred (from the matching *writer* function, constructor defaults or
usage), **[?]** = unknown.

Function addresses are only for cross-reference.

## 0. Common conventions

* Generic chunk header (16 bytes): tag, total size (header included), version, u32
  "header flags". Several cutscene chunks extend the header with extra words that the
  dispatcher reads together with the header (FUN_00438xxx, before calling the reader):

  | Tag | Bytes read after the tag | Extra header words (offset from tag) |
  |---|---|---|
  | CUTS v11 | 0x20 | +0x10 actorCount, +0x14 eventCount, +0x18/+0x1C/+0x20 vec3 |
  | CTAC v9  | 0x14 | +0x10 actorType, +0x14 trackCount |
  | CTTR v6  | 0x10 | +0x10 keyCount |
  | CTAT v1  | 0x10 | +0x10 attachmentType |
  | CTEV v7  | 0x14 | +0x10 eventType, +0x14 eventTime (f32 seconds) |
  | CRNA v0  | 0x10 | +0x10 recordCount |

  Below, "payload offset 0" = first byte after the 16-byte generic header, so the extra
  header words appear first in the payload dumps. **[C]**
* Strings: read 4 bytes at a time until a 4-byte group contains a NUL. Stored size =
  (strlen + 4) & ~3, i.e. always at least one NUL, padded with NULs to a multiple of 4
  (a 4-char name takes 8 bytes). Max 512 chars. **[R][C]**
* All numbers little-endian; floats IEEE f32; quaternions stored (x, y, z, w). **[R]**
* Times are seconds on the cutscene's own clock (starts at 0 when played). **[R]**
* Positions are world coordinates (same space as ENTI/level data, y-down). **[C]**

## 1. Chunk order and linking  **[R]**

The reader keeps a "current cutscene", "current actor", and three counters:

```
CUTS            -> creates cutscene C (or C=null if the name already exists, see 2)
  CTAC          -> C.actors[a++] (a reset to 0 by CUTS); becomes "current actor" A;
                   track counter t = 0; A.tracks = new[trackCount]
    CTTR x trackCount -> A.tracks[t++]
    CTAT x n          -> stored in the first empty slot of A.attachments
                         (array sized by the type-2 actor field "attachCount")
  CTAC ...
  CTEV x eventCount   -> C.events[e++] (e reset to 0 by CUTS)
```
* If the current cutscene is null (duplicate name, unknown class) every CTAC/CTAT/
  CTTR/CTEV returns "not handled" and the loader just skips their bytes.
* CTEV resolves its actor **by name at load time** (case-insensitive compare against
  the current cutscene's actors), so all CTAC of a cutscene precede its CTEVs.
  (In ar_03 some CUTS declare eventCount 0 yet CTEV chunks appear after later
  CUTS — always attach CTEV to the most recent CUTS, bounded by its eventCount.)
* Global cutscene table: up to 200 cutscenes, keyed by name in a sorted name table;
  `FUN_00468590(name)` returns the slot index or -1, `FUN_00468560(name)` the object
  or null. Index is a slot in that table (not file order). Up to 32 may play at once
  (active list 0x642B40, count 0x642B38).

## 2. CUTS v11 (one cutscene)  **[R] + [C] on 232/312/1060-byte samples**

| Payload off | Type | Field (object offset) |
|---|---|---|
| 0x00 | u32 | actorCount (allocates actor array) |
| 0x04 | u32 | eventCount (allocates event array) |
| 0x08 | 3×f32 | vec3 (+0x9C..+0xA4) — **[?]** never read by playback code seen; looks like the editor/placement position of the cutscene |
| 0x14 | string | **name** (unique key; "1", "2", "h_wagon" …) |
| then | u32 | class id (v>4). 0 = standard cutscene; nothing else exists in data **[C]** |
| then | u32 | "networked/ambient" flag (v>5) → byte +0x44 **[I]** (the writer stores byte +0x44 here; reader code drops the value into a local, Ghidra artefact). 0 in all samples |
| then | string | folder name (+0x10) (v>1). Used for the fallback anim path `Cutscenes\<folder>\<anim>.asr`. Empty in samples |
| then | string | audio file (+0x2C) (v≥3). Non-empty ⇒ cutscene has a speech track (+0x8C = true). E.g. `sounds\cutscene\cs01_1.wav`; the game rewrites a leading `sounds\` to `sounds\spch_<lang>\` and plays the .bik stream |
| then | f32 | **length** seconds (+0x3C) (v>3). 0 = open-ended |
| then | table | **character names** (+0x4C) (v>6) |
| then | table | **character model paths** (+0x58) (v>6), parallel to the above |
| then | table | **animation names** (+0x64) (v>6) |
| then | table | **animation file paths** (+0x70) (v>6), parallel to the above |
| then | u32 | **flags** (+0x40) (v>8); the reader then ORs in 4 |
| then | u32 | low 16 bits → +0x46 (v>8) **[?]** (0xFFFF in all samples; default 0xFFFF) |
| then | f32 | **camera FOV** in radians, full angle (+0x48) (v>9). 1.3090 (=75°) in samples |
| then | u32 n, n×u32 | list of resource hashes (+0x7C count, +0x80 data) (v>10) — see 7.4 |

String table format (FUN_004359F0): `u32 count, u32 maxIndex, count × { u32 index,
string }`. Storage is an array of size maxIndex+1 indexed by `index`; unused slots
empty. Actors/events refer to entries by index. **[R][C]**

Sample (ar_03 "1", 232 bytes): 3 actors, 0 events, name "1", class 0, flag 0, folder "",
audio "", length 0, names[0]="judge_dredd", models[0]=
`Characters\judge_dredd\judge_dredd.asr`, anims[0]="judge_dredd_walk",
animPaths[0]=`Characters\judge_dredd\Anims\judge_dredd_walk.ASR`, flags 4, 0xFFFF,
FOV 1.309, 0 hashes. The "h_wagon" sample uses names[0]="H Wagon_ar_03", model
`objects\vehicles\h wagon\h wagon_ar_03.asr` and two anims ("ar_03_anim",
"ar_03_hover_anim"): type-2 actors are any hierarchical model, not just characters.

### Cutscene flags (+0x40)
| Bit | Meaning |
|---|---|
| 0 (1) | On play, set length = max over actors of the end time of the actor's **last** track (last key time + its hold) **[R]** |
| 1 (2) | **Loop**: on reaching length, wrap time and restart (see 6.2) **[R]** |
| 2 (4) | Letterbox + FOV correction while its camera is active. Always set for v9+ files (forced by reader) **[R]** |
| 3 (8) | **Autoplay allowed**: a trigger with "play at level start" only starts it if this is set. Also marks "intro" cutscenes after which the game quicksaves **[R]** |
| 4, 6 | seen set (0x54 on h_wagon) **[?]** |

## 3. CTAC v9 (actor)  **[R] base, [I] type-specific from writers, [C] samples**

Payload: `u32 actorType, u32 trackCount, string name, u32 objectId (v>4)` then
type-specific data.

* name: used for CTEV/CTAT-type-2 lookups and to pair CTTR (CTTR repeats the name).
* objectId: globally unique object id (0x249F1…; ids ≥150000 bump a separate id
  counter). 999 = none. Used only when actors are replicated as world entities.

| Type | Class | Extra payload | Meaning |
|---|---|---|---|
| 0 | camera | none **[C]** | Cutscene camera. Presence ⇒ cutscene takes over the view |
| 1 | camera target | none **[C]** | Point the camera looks at |
| 2 | model actor | 6×u32 **[C size, I order]**: charIndex (+0x60), animIndex (+0x64), animFlags (+0x68), animParam (+0x6C), attachCount (+0x74), unknown (+0x70) | Hierarchical/skinned model (character, vehicle…) playing a default animation |
| 3 | prop | 1×u32 (+0x60) **[I]** | Rigid mesh (by mesh hash, like ENTI props) moved by tracks |

Sample "dredd1": type 2, 1 track, id 0x249F3, char 0, anim 0, flags 1, param 0,
attach 0, unk 0.

* charIndex → names table (+0x4C) and model path (+0x58); animIndex → anim table
  (+0x64) / path (+0x70). -1 = none.
* animFlags is passed to the animation player: bit0 = loop **[I]** (same API as the
  HUD view-model "loop" argument); other bits **[?]**. animParam is the last argument
  of the same call (stored in the anim state) **[?]**; samples use 0.
* attachCount = number of CTAT chunks that follow this actor's CTTRs **[I]**.

## 4. CTTR v6 (motion track)  **[R] + [C]**

Payload: `u32 N (keyCount)` then:

| Field | Size | Condition | Stored |
|---|---|---|---|
| name | string | always | actor name (redundant) |
| positions | N × vec3 | always | key positions |
| key times | N × f32 | v>1 (else 0,1,2…) | absolute cutscene seconds, ascending |
| matrix | 9 × f32 | 3 ≤ v < 6 only | → key 0 rotation |
| key flags | N × u32 | v>3 (else 0) | bit0 = segment from this key is **linear** |
| holds | N × f32 | only if generic-header flags bit0 | per-key dwell time |
| track flags | u32 | v>4 | see below |
| rotations | N × quat(x,y,z,w) | v>5 (else identity) | key orientations |

Size check: N=1, "Camera" (8-byte name) = 4+8+12+4+4+4+16 = 52 **[C]**.
For v<6 the actor class ORs default bits into track flags (not needed for v6).

Track flags (+0x14): **[R]**
| Bit | Meaning |
|---|---|
| 0 (1) | After this track ends, blend (lerp pos / slerp rot) into the next track's first key over the gap until it starts |
| 1 (2) | Orientation = slerp of key quaternions only |
| 2 (4) | Orientation = look along path tangent, but roll taken from key quaternions (camera: roll on top of look-at-target) |
| 3 (8) | Keep the vertical component of the tangent (else heading is flattened to horizontal) |
| 4 (0x10) | Time wraps modulo track duration (looping track) **[I]** (calls a CRT fmod-like routine) |
| 5 (0x20) | Closed path: end tangents wrap around (needs N≥3) |

### 4.1 Evaluation  **[R]**
Internally points are padded with phantom ends: P[0], P[1..N] = keys, P[N+1].
Phantoms: closed path → P[0]=key[N-2], P[N+1]=key[1] (0-based keys); else
P[0]=2·key0−key1, P[N+1]=2·key[N-1]−key[N-2]. N=1: no curve, constant.

Position at time t:
1. Clamp t to [time[0], time[N-1]].
2. Segment i = first i (0…N-2) with t ≤ time[i+1].
3. start = time[i] + hold[i]; u = (t−start)/(time[i+1]−start) if that span > 0 and
   t > start, else 0 (the actor dwells at key i during its hold).
4. If keyflag[i] bit0: lerp(key i, key i+1, u). Else uniform **Catmull-Rom** through
   (key i−1, key i, key i+1, key i+2) with the phantoms at the ends:
   `p = 0.5·((p2−p0)u + (2p0−5p1+4p2−p3)u² + (−p0+3p1−3p2+p3)u³) + p1`.

Orientation at time t (same segment i and fraction u):
* Key rotation R_key = slerp(q[i], q[i+1], u) (standard shortest-arc slerp).
  N=1 → q[0].
* Tangent d = derivative direction of the path at t (the game samples the curve at
  ±ε in arc-length space; N=1 → d = q[0] applied to +Z).
* flags&2 → R = R_key.
* else: if !(flags&8) { d.y = 0; if d.x==d.z==0 then d=(1,0,0) }; R = lookDir(d);
  if flags&4, replace R's roll by R_key's roll.
* lookDir(f): columns X = normalize(cross(+Y, f)) = (f.z,0,−f.x)/|…|, Y = cross(f, X),
  Z = f. The model's/camera's forward axis is **+Z**. Quaternion → matrix is the
  standard row-major R (forward = R·(0,0,1)).
* Consequence: with flags 0 and one key (typical static actor) only the **heading**
  of q is used; pitch/roll in q are discarded. "dredd1" stores q with small tilt.

Arc lengths per segment (for the ε-tangent and for speed queries) are the straight
distance for linear segments, else a 20-step polyline of the spline.

### 4.2 Multiple tracks per actor  **[R]**
An actor's tracks are ordered by start time. Each frame: while the next track exists
and cutscene time ≥ next.time[0], advance the current index (reset to 0 at play).
Evaluate the current track (pos clamps to its last key after it ends). If the current
track has flag bit0 and t is past its end but before the next track's start, lerp/slerp
from its end pose toward the next track's first key by (t−end)/(nextStart−end).

## 5. CTAT v1 (attachment on the current actor)  **[R] base, [I] subtypes, [C]**

Payload: `u32 type, string boneName (+0x08), string label (+0x18), u32 id (+0x24),
u32 flags (+0x14)` then type data. (label/id/flags only if v≥1.)
* boneName: node of the owner's model; the attachment's world transform =
  ownerPos + ownerRot·bonePos, ownerRot·boneRot.
* id: referenced by CTEV types 6/7. flags bit0 = attached when the cutscene starts.

| Type | Extra | Meaning |
|---|---|---|
| 0 | u32 charIndex, u32 animIndex | Extra model on the bone, looping its anim (blend 0.2) |
| 1 | u32 | Rigid mesh on the bone **[I]** |
| 2 | string actorName | Another cutscene actor follows the bone |
| 3 | u32 objectId **[C]** | Existing level object (ENTI id, e.g. 100048) is moved to the bone each frame while attached |
| 4 | 6 u32 (rgb f32×3, size, flags, texture) **[I]** | Corona/flare on the bone |

## 6. CTEV v7 (timed event)  **[R] + [C]**

Payload: `u32 type, f32 time, string actorName (+0x14), u32 unknown (+0x20, v>3;
-1 in samples)` then type data. Event fires once when cutscene time ≥ time;
fired flags are cleared on every (re)play. **[R]**

| Type | Extra payload | Behaviour |
|---|---|---|
| 0 | u32 animFlags, f32 blend, u32 animIndex, u32, u32 (last two v>6) **[C]** | **Play animation** animIndex on the actor (sample: flags 3, blend 0.2 s, anim 1) |
| 1 | u32/f32 (default 1.0) **[I]** | **[?]** |
| 2 | f32 blend seconds, f32 FOV degrees (default 0, 75.0) **[C]** (SP_Menu cam 1: (0, 50), (0, 25), (0, 15), (0, 8), (2, 5), (0, 15), (0, 40), (2, 75)) | **Camera field of view**: the full horizontal angle, as the cutscene's own +0x48 (1.309 rad = 75°) **[R]**; blended over the time **[I]** |
| 3 | type-0 fields + f32 speed (+0x40, def 1) + f32 duration (+0x44) **[I]** | Play a layered anim with speed; stop it after duration (0 = never) **[R]** |
| 4 | u16 id, u16 pad **[I]** | Send logic signal `id` (value 999) to the level script; also fired when a cutscene is skipped/finished early **[R]** |
| 5 | 2×u32 **[I]** | **[?]** |
| 6 / 7 | u32 attachmentId **[C]** | Enable / disable the actor's attachment with that id **[R]** |
| 8 | none | **[?]** |
| 9 | vec3 from, vec3 to, u32 mode, then up to 22 f32 beam parameters **[C]** (SP_Menu 'efx': five at 0 s, see 7.6) | **Beam** in the beam pool (0x41D6B0, handle at +0x9C, freed on stop by 0x4675F0) **[R]** |
| 1000/1001/1002 | game-specific | 1000 spawns something at the actor's "muzzle" bone; 1002 has a vec3 + string (default 1.0, 5.0 — likely a positional sound) **[I]** |

## 7. Runtime model

### 7.1 Starting  (ENTI type 3 trigger + cutscene play)  **[R]**
Trigger object: name (+0x10), flags (+0x1C), elapsed (+0x20). ENTI blob: `u32 v,
string name, [v≥1 u32 flags], [v≥4 f32 elapsed]`; v0 ⇒ flags=1; v1 keeps only bit0;
v2 clears bit2; afterwards bit4 := bit3.
Trigger flags: bit0 play at level start, bit1 disabled, bit2 suspended-by-game, bit3
currently playing, bit4 resume-from-save pending, bit5 "stop instead of play".
Per frame: if bit3, elapsed += dt. If bit0: clear it; if the cutscene's flags bit3 is
set → start(at 0). If bit4: clear; if bit3 → start(at elapsed).
start(): if bit1 → nothing. If cutscene's +0x44 byte is set → play() directly (if not
already playing); otherwise a "run cutscene" message spawns a runner entity which plays
it from the given time and ticks it **[I]**. Either way set bit3. With bit5 → finish
(fire pending type-4 events, end).
Level logic can also fire a trigger by message (handler not decompiled) **[I]**.

play() (vtable+8, FUN_00463490): stop if already playing; time=0; playing=1;
reset every actor (creates model instances, starts default anims, positions at t=0);
any type-0 actor ⇒ **camera cutscene**: set global "cutscene camera active", set the
view FOV to +0x48 (×letterbox correction if flag bit2); if flags bit0 compute length;
reset all events; start the speech stream if any; add to the active list.

### 7.2 Per frame  (FUN_00463790)  **[R]**
```
if speech pending start: dt = 0 until the stream reports started
if length != 0 and time == length: stop(); end(); return      // non-loop end
time += dt
if length != 0 and time >= length:
    if !(flags & 2): time = length (dt trimmed)
    else: time = wrap(time, length); stop(); play(); time = wrapped   // loop restarts events/anims
for actor: actor.update(dt)     // tracks → pos (+0x2C) and 3×3 rot (+0x38); attachments follow
for event: if !fired and time >= event.time: fired = true; event.fire()
           else if fired: event.tick()    // e.g. type 3 stops its anim after duration
```
* Cutscenes with byte +0x44 set are ticked by a global per-frame loop; others by their
  runner entity **[I]**.
* is-running(t) (FUN_00463D10): length==0 or looping → true; else t < length.
* stop() (vtable+0xC, FUN_00463670): playing=0; events' cleanup; actors' stop
  (**model instances are destroyed — actors vanish when a cutscene stops**); stop
  speech; clear "cutscene camera active"; remove from active list.
* skip (vtable+0x10): if length==0 or looping → stop; else seek to length+1 and tick.
  seek(t): if t < now, restart; then tick by (t − now).

### 7.3 Actors per type  **[R]**
* Camera: pos from its track. If a camera-target actor (first type-1 actor) has
  tracks: forward = normalize(target.pos − cam.pos), R = lookDir(forward) (+ roll from
  the camera track if its flags&4). Else orientation from its own track. The view uses
  this pose and FOV +0x48 while the cutscene plays; with flag bit2 black bars are drawn
  top and bottom (bar fraction from the cinematic vs screen aspect).
* Camera target: pos from its track only.
* Model actor (type 2): on play, create a model instance from character name
  names[charIndex] (lookup by name hash of the hierarchy/skeleton) and start clip
  anims[animIndex] with animFlags, blend 0, animParam. Each frame pos/rot from tracks;
  the instance is drawn at (pos, rot). Anim events (type 0/3) switch/layer clips.
  Clip lookup is by name hash and must match the skeleton. If a clip is not loaded the
  game loads animPaths[i] if non-empty, else `Characters\<charName>\Anims\<anim>.asr`,
  then `Cutscenes\<folder>\<anim>.asr`.
* Prop (type 3): rigid mesh instance moved by tracks.

### 7.4 Overlay
While a camera cutscene plays, an event can select an entry of the CUTS hash list
(+0x80); for 5 s after it was set the cutscene draws that resource (vtable+0x20)
**[I]** (probably a caption/image; samples have no entries).

## 8. CRNA v0 — not cutscene data  **[R][C]**
Level coronas (light flares). Payload `u32 count`, then count × 48 bytes:
f32 r, g, b; f32 size; i32 texture index (into the level texture list, −1 none);
vec3 position; vec3 direction (unit); u32 flags (bit0, bit1 → two corona switches;
bit31 = disabled record). Defaults: rgb 1, size 0.5, tex −1.

## 9. What the engine does (src/formats/asura/Cutscene, src/game/CutscenePlayer, src/engine/Cutscenes.cpp)

* Every level's CUTS/CTAC/CTTR/CTAT/CTEV chunks are decoded in file order
  as section 1 says; the log lists each cutscene (actors, models, cameras,
  events, length, flags) and each type 3 trigger.
* A trigger with flags bit 0 plays its cutscene at level start when the
  cutscene's flags have bit 3, as the original. Message 3 or 5 to a
  trigger plays it: **inferred** (the handler is not in the export; SP_Menu's
  script sends 3 to its trigger 100005 at 0 s).
* Tracks, holds, Catmull-Rom and linear segments, key slerp, look along the
  path, track-to-track blends, the clock, the length (flag bit 0), looping
  (bit 1) and events firing once are as sections 4, 6 and 7. Event types 0
  and 3 switch the actor's clip, blending from the clip before over the
  event's blend time (bone by bone: positions lerped, rotations slerped;
  the blend's shape is ours); type 2 sets the camera's field of view;
  type 4 sends that stored list (sender 999, **inferred**). The others are
  not acted on.
* Model actors use the character model named in the cutscene (else the stem
  of its model path) with clips found by name that fit its skeleton; they
  are drawn only while their cutscene plays, at the track's full pose.
* Props such as the menu's crystal_containment, console_button and
  Chamber_flaps are **multi-part models** (mesh id 5), not skinned ones. The
  original draws one of them bone by bone (0x483570 → 0x4726D0): part i with
  bone i's world matrix, skipping empty parts, so each part's vertices are
  about its bone. The engine does the same with the skeleton of the same
  name in the model's file and the clip the cutscene names
  (crystal_containment: 6 tracks). Part materials go through the material
  table (the loader 0x483D80 calls 0x4045C0, as every mesh loader does),
  and that table is the **last MTRL chunk before the model in its file**:
  each MTRL replaces it (0x438F90 → 0x404590), as each TEXT replaces the
  texture table (0x43A430 → 0x4067C0). So a prop's material slot names a
  texture of the last TEXT before that MTRL. (The first build used the
  level's main list instead and the props came out untextured white.) particle_bloke (the chamber steam actors) is all empty parts:
  the steam is particles, from SP_Menu's four ENTI 0xA emitters (not drawn
  yet).
* On the menu backdrop a playing cutscene's camera (looking at its camera
  target) gives the view, with the cutscene's field of view: the original
  (0x41D000) halves the angle, takes its tangent and divides by the aspect
  for the other axis, so the angle is horizontal and the focal length is
  half the width over tan(fov / 2).
* **Menu cameras "cam 1".."cam 5"** (decoded by hand from the report's
  bytes; the function is not in the export). When the menu level is set
  up (code at 0x4908D1), the front end gives 'efx' and 'psi judge 1'
  flag 8 (may autoplay), clears flag 4 (letterbox) on every cutscene,
  and sets its camera index and timer to 0. SP_Menu's script then starts
  cam 1 (list 4: message 3 to its trigger). Each frame (0x490E87, skipped
  in front-end state 4 or with no backdrop) it adds the frame time to
  the timer; past 5 s (0x5ECC90) it finds the trigger of the current
  name (0x490DE0, a table of five name pointers at 0x6147D8) and sends
  it message 4, steps the index (index + 1) mod 5, sends message 3 to
  the next name's trigger, notes that cutscene's length (5 when it has
  none) in a field whose use is not traced, and sets the timer to 0.
  Ours does the same, with the table taken as cam 1..cam 5 in order
  (inferred: the table is filled at run time) and message 4 stopping a
  trigger's cutscene (inferred from this use).
* Cutscene models are lit as the original lights models: the three
  strongest LITE lights in reach of the model's position, colour x
  max(0, normal . direction), no ambient (docs/FORMATS.md "Level lights").
  A skinned model's normals stay as in its bind pose (ours). The fixed grey
  used before made the props light grey: level colours are drawn doubled,
  as the pixel shader does.
* **Beams (event 9).** The original keeps a pool of up to 256 beams
  (0x623AD8, 0xF4 bytes each). Making one (0x41D6B0) takes the two ends
  and a block of parameters: width at full life and at the end, a speed
  for each end along the beam, a fade rate, a texture quarter (1 top
  right, 2 bottom left, 3 bottom right, else top left of
  specialfx\beams.bmp; the event stores it as a float, 1.0 by default in
  its constructor 0x4679D0, so we take its whole part: inferred, after the
  raw bits drew SP_Menu's column red where the original's is blue or white;
  the report lists each quarter's average colour), and two colours (the start's and the end's), each
  at full life and at the end. Each frame (0x41DE10) life falls by rate x
  frame time from 1, the widths and colours are blended by life, the ends
  move, and a beam at life 0 is removed. Drawing (0x480720, set up by
  0x480660) makes a six-corner strip across the beam as the camera sees
  it, with a cap at each end. SP_Menu's 'efx' holds five: four from the
  room's corners to just above the central platform, and one straight up
  out of it (the column of light).
  Ours: the parameters are decoded as stored after the mode word (21 of
  them; the 22nd keeps its default), and a beam stays at full life while
  its cutscene plays (SP_Menu's fade 30 a second would end it in a frame;
  the event's per-frame code is not in the export, so how it stays lit is
  inferred). Drawn additively (the blend mode the original sets, 5, is
  taken as additive: inferred).
* In a level (this round): a playing cutscene with a camera actor takes the
  view (`cutsceneViewActive`, the original's 0x6214D0) and the player's
  controls: no movement, firing or use ray, the HUD is not drawn, the view
  goes back to where the player was looking when it ends. The letterbox
  (flag bit 2) is drawn as `FUN_00468330` does: black bars top and bottom,
  each e = b / (2b + 1) of the height, b = (C / A − 1) / 2, with A the
  screen's aspect (0x613D14) and C the cinematic aspect (0x613E9C, a .data
  word the export does not hold: ours 16/9, so a 4:3 screen gets bars of
  1/8 and a 16:9 one none). The speech track plays: CUTS's audio name with
  "sounds\" replaced by "sounds\spch_en\" and the extension by .bik
  (the PC files are Sounds/Spch_En/Cutscene/CS02_2.bik), streamed as the
  music is; it stops with the cutscene. Skipping (FUN_00487800's part): a
  key skips every playing cutscene unless one has played less than 2 s
  (0x5EA00C); a skip runs a cutscene with a length to its end so its
  remaining events fire (type 4 signals included), a looping or lengthless
  one stops.
* **Ours / not yet:** the field of view blends linearly and its letterbox
  correction 1 / (1 − 2e) (FUN_004682B0) is not applied; the clock runs
  from play rather than from the speech stream's start; which keys skip
  (FUN_00408340) is not traced (ours: any key or mouse button); layered
  clips (event 3) replace the clip instead of layering; attachments and
  roll from the keys (track flag 4) are not applied; particles.