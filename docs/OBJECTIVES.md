# Objectives

How the original runs player 1's objectives, the objective marker points and
the objectives list. Worked out from the Ghidra export and the user's reports
(the `objs` chunks of every level, and the player records in the save games,
which use the same format). Everything is described in our own words; no code
is copied.

## What the engine does now

| Part | Where | Status |
|---|---|---|
| `objs` decoding (kinds 0, 2, 4, 5, 6, 7, 8, 9) | formats/asura/Objectives | Kinds 2, 4, 6, 8 and 9 match the arcade levels byte for byte; 0, 5 and 7 follow the saves (inferred field order) |
| Messages to player 1: 5 (trigger), 0x8001 (activate), 0x8002 (set state) | game/Objectives | Inferred (the handler, vtable 0x5EFF34 slot 1, is not in the export) |
| Action slots: 1 activate, 6 send a message, 8 end the level | game/Objectives | Inferred from the data; the end of the level is only logged (no results page yet) |
| HUD texts on a change (0x55E4A0) | game/Objectives → HUD text type 1 | From the code. Showing the active objectives at the level's start is inferred (the client copy is built from the first broadcast) |
| Reward to the law meter, fatal failure | game/Objectives | From the code; the law meter is drawn from it |
| Kind 5 (characters to bring in) | game/Objectives::step | Inferred: complete when every listed character is arrested, failed when fewer than the minimum can be |
| Counters (kinds 2, 6, 8, 9), kind 7 (rescue), kinds 0/1 on their own | | Not run yet: their evaluators are missing from the export |
| Marker points (ENTI 0x800B): shown on 3, hidden on 4, removed on 2 | engine/ObjectivesPlay | Record from the code; messages inferred |
| Objective's own marker (0x560F90) | engine/ObjectivesPlay | From the code |
| Marker drawing (0x4E6330): diamond, pointer, distance, off-screen pointer | engine/GameHud | From the code (docs/HUD.md 3.10) |
| The objectives list on the Scores key (Tab, page 0x1D) | frontend (page 0x1D) + engine/ObjectivesPlay | A menu page: opening it pauses play and sounds like the pause page (0x486240), Tab or Escape closes it, left/right switch with the pause page. It is a list page with no rows (panel, header, corner brackets, title "OBJECTIVES") with the objectives drawn as the page's draw method (0x48D8E0, section 6.2) lays them out. Not done: the page's scroll (+0x114) for lists longer than the panel |

The report's first section lists every `objs` chunk as decoded and every
marker point; its executable section dumps the vtables and handlers below
(section 7) and page 0x1D's draw method.

## 0. What the export lacks (read this first)

The export holds only functions that Ghidra reached by direct calls. Almost every method that is
reached only through a vtable is **missing** for this subsystem:

* the message handler (slot 1) of the server container (vtable 0x5EFF34) and of the client mirror
  (vtable 0x5EEB7C);
* the per-kind readers (vtable +0x20) for kinds 0, 1, 2, 4, 5, 6, 7 and 9, the writers (+0x24) and the
  evaluators (+0x3C) of most kinds. There are gaps in the export at 0x55FB60–0x55FCD0,
  0x55FFF0–0x560150, 0x5601A0–0x560390, 0x560700–0x560920 and 0x560B30–0x560C10;
* the code that runs the 16-byte "action slots" (section 1.4);
* the marker entity's message handler (vtable 0x5F0F34);
* the draw method of page 0x1D (0x48D8E0). Only its first 192 bytes are in the report.

So the byte layouts of those kinds come from data (level chunks + saves, which share the format),
not from their reader code. Behaviour that only those methods implement is inferred from data and
from the helper functions that *are* exported.

---------------------------------------------------------------------------------------------------

## 1. `objs` chunk byte layout

### 1.1 Chunk header and top level [C]

* Chunk tag `objs` (0x736A626F), dispatched at export line ~249427.
* `FUN_00458580` copies 16 bytes into chunk+4: size (+4), version (+8), an unknown word (+0xC), and
  **owner entity id** (+0x10). The owner is always 1000, player 1.
* The payload is then (size − 0x14) bytes. It starts right after the owner id, so the hex dumps in
  the report start with `E8 03 00 00`, the owner id itself.
* All 24 chunks are version 4.

`FUN_00552590` (owner = chunk+0x10):

1. Find the owner entity in the character table `DAT_0067d7b4` (`FUN_004c1070`). If it exists and
   already has an objectives container at entity+300 (0x12C), use that container.
2. Otherwise create a new container:
   * 16 bytes, base constructor `FUN_0055da30`;
   * vtable 0x5EFF34;
   * +4 = node list (head/cursor pair);
   * +8 = owner id;
   * +0xC = resend timer 2.0f.

   Push it on a pending list (`FUN_0055e3e0`, globals 0x6846C0/C4/C8). At level start
   `FUN_0055eea0` (called from 0x485xxx) attaches each pending container to its owner
   (`FUN_004c4920`). It then calls node vtable +0x38 on every node, a post-load hook [U what it does].
   Containers whose owner is missing are deleted. [C]
3. Read the rest of the payload into a buffer and call `FUN_0055eb20` (the node list).
4. If chunk version > 1, read u32 `hasNames`. If that is non-zero and the version is > 3, read u32
   `count`, then `count` entries of:
   * u32 objective index;
   * cstring name, padded to 4;
   * cstring description, padded to 4.

   **These names are read and thrown away** (the strings are freed). They are editor names such as
   `DREDD_TEXT_ID_ARCADE01_OBJ_NAME` and are not used at run time. [C] The u32 equals the objective's
   index (ar_02: 8). [C from data]

`FUN_0055eb20` (node list) [C]:

```
u32 mode            // 1 in all files and saves
u32 count
repeat count:
    u32 kind
    if mode == 1: u32 index   // node id (+0xC); else ids come from global counter 0x6846BC
    <node data, read by the new node's vtable +0x20>
```

* The global id counter is raised to index+1 whenever a file index is ≥ the counter.
* Each node is pushed on the **front** of the container's list (`FUN_0055d920`, so the list order is
  the reverse of the file order). Its container link and owner are set (`FUN_0055f1a0`: +0x20 =
  container, +0x10 = container's owner id). Then vtable +0x38 is called.

Factory `FUN_0055de70(kind, index, cursor)` [C]:

| kind | size | constructor | vtable | notes |
|---|---|---|---|---|
| 0 | 0xE0 | FUN_0055FDC0 | 0x5F6DA8 | +0xDC=999, latch(+0x14)=1 |
| 1 | 0xE0 | FUN_0055FEA0 | 0x5F6DE8 | +0xDC=999 |
| 2 | 0xF4 | FUN_0055D2F0 | 0x5F6AA8 | +0xDC..+0xF0 = 0 |
| 3 | — | **no case**: the factory returns null and then calls +0x20 on it, so kind 3 must never appear in a file | | |
| 4 | 0xE8 | FUN_0055D230 | 0x5F6A68 | +0xDC=999, +0xE0=1, +0xE4=2 |
| 5 | 0x1E0 | FUN_0055D410 | 0x5F6B20 | 30 pairs {entity=999, status=0} at +0xE8; +0x1D8=0; byte +0x1DC=1 |
| 6 | 0xF0 | FUN_0055D520 | 0x5F6B98 | +0xDC..+0xE8=0, byte +0xEC=0 |
| 7 | 0x194 | FUN_0055D620 | 0x5F6C10 | 20 pairs at +0xE8; +0x188=0, +0x18C=0, byte +0x190=0 |
| 8 | 0xE8 | FUN_0055D730 | 0x5F6C88 | +0xDC,+0xE0,+0xE4 = 0 |
| 9 | 0xF0 | FUN_00560F40 | 0x5F6F18 | +0xDC..+0xEC = 0 |
| (group) | ≥0xEC | FUN_00560C10 | 0x5F6E68 | child list at +0xE8; reader FUN_0055FB00; **not reachable from the factory** [C]. Its client twin is kind 3 [I] |

All server kinds derive from the base class (constructor `FUN_0055f4a0`, vtable 0x5F6D50).

### 1.2 Base node fields (server object, constructor FUN_0055F4A0) [C unless marked]

| off | init | meaning |
|---|---|---|
| +0x04 | 2 | **state**: 0 = failed, 1 = complete, 2 = in progress (display: section 4) [C] |
| +0x08 | 0 | **order key**. `FUN_0055d950` sorts a node list by this [C]. In SP_00 it follows the training order 0..7 [I: display order] |
| +0x0C | index | node id |
| +0x10 | — | owner entity id (1000) |
| +0x14 | 0 | flags bit0, **latch**: once complete, stop re-evaluating (`FUN_005612f0`) [C] |
| +0x15 | 1 | flags bit1, **active / revealed**. Only active nodes are evaluated (`FUN_0055daa0`, via vtable +0x10 [I]), listed (`FUN_004e0de0`) and get a marker (`FUN_00560f90`) [C for the marker; I for vtable +0x10 = this flag] |
| +0x16 | 0 | flags bit2, **fatal (primary)**. On failure it sends 0x8015 → mission failed (`FUN_00561280`) [C]. Nodes with this bit clear are **secondary** objectives and are counted on the results page (`FUN_00488c80`) [C] |
| +0x18 | 999 | **marker entity id**: the HUD marker follows this entity [C] |
| +0x1C | 2 | **marker state**: the marker is drawn only while state == this value [C] |
| +0x20 | 0 | container pointer |
| +0x24 | 1 | **title string id** (main LTXT) [C] |
| +0x28 | 1 | **description string id** [C] |
| +0x2C | 0 | **reward**: added to the owner's law meter (+0xF8, clamped 0..100 by `FUN_004c5530`) on completion [C for the add; I that +0xF8 is the law meter] |
| +0x30 | 0 | number of action slots (≤10) |
| +0x34 | | 10 action slots × 16 bytes, defaults {2,0,0,?} (section 1.4) |
| +0xD4 | 1 | unknown, 1 in every sample [U] |
| +0xD8 | 0 | unknown, 0 or 1 [U] |
| +0xDC.. | | per kind |

### 1.3 Common readers (exported) [C]

**R_counter = `FUN_0055f890`** (kinds with a target/progress counter):

```
u32 ver
ver 1: u32 target(+0xDC)  u32 progress(+0xE0)  u32 perUnitReward(+0xE4)
ver 0: u32 target(+0xDC)  u32 progress(+0xE0)               (+0xE4 = 0)
other: stop (nothing more is read)
then R_base
```

**R_base = `FUN_0055f600`** (action slots), then R_tail:

```
u32 ver
ver 2: u32 count(+0x30) u32 (+0xD4) u32 (+0xD8)  then count × 16-byte slot {a,b,c,d}
ver 1: u32 count                                  then count × 16-byte slot
ver 0: u32 count                                  then count × 12-byte slot {a,b,c} (d = 0)
other: stop
```

At most 10 slots are stored. With v1/v2, slots past 10 are **not skipped**, which would misalign
the stream. No data has more than 5. Then R_tail.

**R_tail = `FUN_0055f280`**:

```
u32 ver
ver ≥5 (8 words): state, order, title, desc, reward, flags, markerId, markerState
                   ver 5 forces fatal(+0x16)=0
ver 4 (7 words):  state, order, title, desc, flags, markerId, markerState   (reward = 0)
ver 3 (5 words):  state, order, title, desc, flags                          (reward = 0)
```

* flags: bit0 → +0x14 latch, bit1 → +0x15 active, bit2 → +0x16 fatal.
* **Only the low 3 bits mean anything.** The writer (`FUN_0055f1e0`) leaves the upper 29 bits as
  uninitialised stack memory. This is why the files show words like 0x0040A626 and the saves show
  405802988.

**R_group = `FUN_0055fb00`**:

```
u32 ver
ver 0: u32 n, then n × (u32 kind, u32 index, <node data>)   // children built with the factory, own list at +0xE8
then R_counter
```

Writers: `FUN_0055f760` (writes base v2, then `FUN_0055f1e0` = tail v6). The container writer
`FUN_0055dd70` writes mode 1, count, then per node kind (vtable +0xC), id, and data (vtable +0x24).
**The save record of player 1 uses this exact format**, so saves and level files decode with the
same grammar. [C for the container writer and base writers; I that the per-kind writers mirror the
readers. Every save parses cleanly with it.]

### 1.4 Action slot (16 bytes) [I]

`{u32 when, u32 target, u32 action, u32 arg}`. The code that runs these is missing. Every slot seen:

| slot | where | reading |
|---|---|---|
| {1, 0, 8, 0} | every arcade objective | when complete → **end the level (success)** [I] |
| {2, 0, 8, 0} | SP_08 "Re-Initialise the Sentry Guns" | the same action; `when`=2, see below [U] |
| {1, N, 1, 0} with N a node id | SP_00 chain 7→3→1→9→2→5→6, SP_08 5→3? | when complete → **activate objective N** (set +0x15, which shows "Objectives Updated" + its title) [I, strong: the chain follows the training order exactly] |
| {2, 7, 1, 0} | SP_08 | as above, `when`=2 |
| {1, E, 6, m} / {0, E, 6, m} | many; E = marker, timer, counter, mover or music cue; m ∈ {3,4,5} | **send engine message m (3 enable, 4 disable, 5 trigger) to entity E** [I, strong: the targets are exactly the entity types that use 3/4/5. ar_08 sends 4 to its own 0x800B marker on completion] |

* `when`: 1 = on completion, 0 = on failure [I]. 2 is the constructor default and is also used with
  real actions: probably "on either outcome" [U].
* The only exported helper that looks like part of the action code is `FUN_0055e5c0(a, b)`. It
  posts 0x8058 {a, owner id, b} (route 0), and the game controller `FUN_004def50` re-posts it with
  route b from the owner [C]. Its role is [U].

### 1.5 Per-kind node data (what follows `kind, index`)

| kind | node data | confidence |
|---|---|---|
| 0 | R_base | [I] from save5 ("Open the Secured Access Gate") |
| 1 | not seen in any data | [U] |
| 2 | 4 words {0, 0, 999, 8} (meanings unknown; 999 = "any entity"?), then R_counter | [C] byte-exact on ar_02 (196 bytes) |
| 4 | 4 words {ver=0, triggerEntity(+0xDC), +0xE0 (=1), +0xE4 (=2)}, then R_base (**no** R_counter) | [C] byte-exact on ar_03/05/07 (180 bytes) and 18 save nodes |
| 5 | {ver=2, n, minAlive?(+0x1D8: 0,3,4), arrestFlag(byte +0x1DC: 1 = arrest objective, 0 = kill)}, then n × {entityId, status}, then R_counter (target = n) | [I] from saves (the field order inside the own block is not from code) |
| 6 | 3 words {ver=1, x (0 or 21), y (0 or 1)}, then R_counter | [C] byte-exact on ar_04/ar_06 (192 bytes) |
| 7 | {ver=3, n, a (1 or 3; minimum to save?), b=0, c=0}, then n × {entityId, status}, then R_counter | [I] from saves |
| 8 | R_counter directly | [C] byte-exact on ar_01 (below) |
| 9 | 3 words {ver=0, 5, 0x11FDECE0 (hash?)}, then R_counter (target 8) | [C] byte-exact on ar_08 (208 bytes) |

### 1.6 Worked example: ar_01 (180 bytes) [C]

| words | reader | meaning |
|---|---|---|
| E8030000 | chunk +0x10 | owner 1000 |
| 01000000 | FUN_0055eb20 | mode 1 |
| 01000000 | | 1 node |
| 08000000 | | kind 8 |
| 00000000 | | index 0 |
| 01000000 | FUN_0055f890 | counter ver 1 |
| 10000000 | | target +0xDC = 16 |
| 00000000 | | progress +0xE0 = 0 |
| 00000000 | | per-unit reward +0xE4 = 0 |
| 02000000 | FUN_0055f600 | base ver 2 |
| 01000000 | | 1 slot |
| 01000000 | | +0xD4 = 1 |
| 00000000 | | +0xD8 = 0 |
| 01000000 00000000 08000000 00000000 | | slot {when 1, target 0, action 8, arg 0} = on complete, end level |
| 06000000 | FUN_0055f280 | tail ver 6 |
| 02000000 | | state 2 (in progress) |
| 00000000 | | order 0 |
| F6020000 | | title 0x2F6 "Destroy the undead!" |
| F7020000 | | desc 0x2F7 "Only perfect headshots will lay them to rest." |
| 00000000 | | reward 0 |
| 26A64000 | | flags: low bits 110b → active, fatal, not latched (upper bits are junk) |
| E7030000 | | marker 999 (none) |
| 02000000 | | marker state 2 |
| 01000000 | FUN_00552590 | hasNames = 1 (version 4 > 3) |
| 01000000 | | 1 name entry |
| 00000000 | | objective index 0 |
| "DREDD_TEXT_ID_ARCADE01_OBJ_NAME\0" | | 32 bytes, discarded |
| "DREDD_TEXT_ID_ARCADE01_OBJ_DESC\0" | | 32 bytes, discarded |

Total: 29 words + 64 = 180 bytes. ✓

Other arcade heads (same tail):

| level | kind / index | node data | objective |
|---|---|---|---|
| ar_02 | 2 / 8 | {0,0,999,8} + counter {1,20,0,0} | "Complete the training program / Arrest 20 hoods…" |
| ar_03, 05, 07 | 4 / 0 | {0,100036 or 100041 or 100058,1,2} | "Survive" objectives |
| ar_04 | 6 / 0 | {1,0,1} + counter {1,60,0,0} | "Clear the streets" |
| ar_06 | 6 / 0 | {1,0,0} + counter {1,30,0,0} | "Escape: Kill the Lugosi family thugs" |
| ar_08 | 9 / 2 | {0,5,0x11FDECE0} + counter {1,8,0,0} | "Escort the dignitaries"; slots {1,0,8,0} and {1,100053,6,4} (100053 is the level's 0x800B marker: hide it) |

### 1.7 Saves decode with the same grammar [C]

save0 (SP_00 training) player record, node list (mode 1, 7 nodes):

| id | kind | state | order | title | data | slots |
|---|---|---|---|---|---|---|
| 6 | 7 | 2 | 7 | 574 Rescue the hostage | {3,1,1,0,0, (100045 hostage, 0)} + counter {1,1,0,0} | – |
| 5 | 4 | 2 | 6 | 573 Blast through the weapon training | trigger 100029 (counter) | {1,6,1,0} |
| 1 | 4 | **1** | 3 | 569 Complete the jump course | trigger 100159 (volume) | {1,9,1,0} |
| 2 | 4 | 2 | 5 | 570 Lead Tek Judge Bellis to the elevator | trigger 100181 (counter) | {1,5,1,0} |
| 3 | 4 | **1** | 1 | 571 Grab your helmet | trigger 100081 (timer) | {1,1,1,0} |
| 7 | 4 | **1** | 0 | 568 Make your way to the Lecture Hall | trigger 100052 (volume), reward 25 | {1,3,1,0} |
| 9 | 5 | 2 | 4 | 572 Arrest the serving droid | {2,1,1,1,(100164,0)} + counter {1,1,0,0}; marker 100164 | {1,2,1,0} |

* Flags: the done nodes and the current node (9) have the active bit. The not-yet-reached ones
  (2, 5, 6) do not. Every node has fatal set.
* Chain: 7 → 3 → 1 → 9 → 2 → 5 → 6.

---------------------------------------------------------------------------------------------------

## 2. Per-kind behaviour

### 2.1 Common run-time logic (exported) [C]

* **Container update `FUN_0055daa0`** (server; vtable slot not known):
  * For each node: if node vtable +0x10 (active, [I]) is true and the level is not failed
    (`DAT_0066c3d8` ≠ −1), call node vtable +4, the evaluate step.
  * When host/single-player (`DAT_00614118`): count +0xC down by frame dt. On reaching ≤ 0, call
    every node's vtable +0x34 (re-broadcast) and reset the timer to 2.0 s.
* **Generic evaluate `FUN_005612f0`**:
  * Skip if failed (state 0) or latched-complete (state 1 with +0x14).
  * Otherwise ask vtable +0x3C for the new state. If it changed: store it, call +0x34 then +0x2C
    (broadcasts), then the outcome effects.
* **Counter evaluate `FUN_00561ab0`**: the same, but it also notices changes of progress (+0xE0).
  On a change:
  * store the state;
  * +0x2C, +0x34;
  * `FUN_00561360(Δprogress)`: law += perUnitReward(+0xE4)·Δ, and if now complete also
    law += reward;
  * then the outcome effects.

  As decompiled, the reward is therefore added **twice** when the last increment completes it. The
  outcome step adds it again. Keep or fix deliberately.
* **Set state `FUN_00561330`**: store; if changed: +0x34, outcome effects, +0x2C. This is likely what
  0x8002 uses [I].
* **Outcome effects `FUN_00561280`**:
  * state 1 → owner's law meter += reward (+0x2C);
  * state 0 with fatal → post 0x8015 (route 0, sender owner).

  The controller (`FUN_004def50`) handles 0x8015:
  * `FUN_00485700` sets the level state `DAT_0066c3d8` = −1 (mission failed) unless it is already 1;
  * re-posts 0x8015 with route 10.

  When failed, the HUD shows "Mission Failed" and hides the law meter and markers (HUD.md). [C]
* **Character status `FUN_00561460`** (single target at +0xDC in the character table 0x67D9A0):
  * health ≤ 0 → 0 (failed);
  * char+0x338 bit 4 (already arrested, see SCRIPTING.md) → 1 (complete);
  * else → 2.

  This is the evaluator of a "bring in this character alive" kind: kind 0 or 1 [I which one].
* **Group evaluate `FUN_0055fa30`**: progress(+0xE0) = number of children whose state is 1. Any
  failed child → return 0 (failed). Otherwise return the node's current state (completion is decided
  elsewhere) [C/U].
* **List add `FUN_00561580` (kind 5, max 30) / `FUN_00561810` (kind 7, max 20)**: append an entity
  (which must exist in the character table and not already be listed) with status 0, and increment
  +0xDC (so +0xDC = list length = target) [C]. Their callers are missing.

### 2.2 Kinds (meaning) [I unless marked]

| kind | meaning | completes | fails | HUD status text |
|---|---|---|---|---|
| 0 | plain script objective, latched | by message (0x8001/0x8002) or the single-target rule [U] | by message | COMPLETE/INCOMPLETE/FAILED |
| 1 | single character (+0xDC), "arrest alive" via FUN_00561460 [U] | target arrested | target dead | same |
| 2 | counter, "Arrest N" (ar_02: 20 hoods) | progress ≥ target | [U] | "%d/%d" |
| 4 | **logic-trigger objective**: completes when the objectives object receives **message 5 whose sender is +0xDC**. In SP_00 the four trigger entities' C lists each send 5 to 1000 (lists 13, 30, 56, 18/64), and logic lists always use their own id as sender (SCRIPTING.md 0.6). +0xE0 = 1 and +0xE4 = 2 may be the states for 5 and 4 [U] | 5 from trigger | [U] | word |
| 5 | **list of named characters to bring in** (gangs, demonstrators, "kill the vampires in the shop"). Per-entity status 0 = pending, 1 = done (arrested, counted as "Arrested:"), other = dead [I]. byte +0x1DC = arrest objective (shows "Arrested: n"); +0x1D8 = minimum that must come in alive ("we need at least 4 alive": 4) [I] | all handled | fewer than +0x1D8 can still be arrested [U] | "%d/%d" + "\nArrested: n" (FUN_00560470, string 0x9B) |
| 6 | **kill/clear counter** (ar_04 60, ar_06 30, SP_01 "Kill the Vampires" 21) | progress ≥ target | [U] | "%d/%d" |
| 7 | **rescue/escort list** (hostage, civilians, survivors). Per-entity status 1 = rescued, 2 = casualty; +0x188 = minimum to rescue [I] | enough rescued | too many casualties [U] | "%d/%d" + "\nRescued: n\nCasualties: m" (FUN_00560a00, strings 0xF5, 0x37F) |
| 8 | **counter** (ar_01: 16 undead, perfect headshots only) [U what counts] | progress ≥ target | | "%d/%d" |
| 9 | **escort count** with a hash (template or group?) and 5 (minimum survivors?) | [U] | [U] | "%d/%d" |
| group | children; progress = children complete; fails if any child fails | [U] | any child | "%d/%d" |

Progress is shown as "%d/%d" in yellow, or green when progress == target (section 4).

---------------------------------------------------------------------------------------------------

## 3. Message handling

### 3.1 Inbound to player 1 (1000) [C routing, I meaning]

`FUN_004c7910` (player 1's handler) first calls the container's vtable +4 (handler missing) with
**every** message, then handles its own ids. Level data sends:

| msg | payload | count | meaning |
|---|---|---|---|
| 5 | none | 36× | "trigger": completes every kind-4 node whose trigger entity == the message's sender (m[1]) [I, strong] |
| 4 | none | 1× | probably resets/fails the kind-4 node of that sender (sets +0xE4 state?) [U] |
| 0x8001 | u32 id | 39× (SP_01 sends 9, 7, 8 at start; SP_02 0) | **activate objective id** (set active, which posts "Objectives Updated" + title) [I]: the same effect as the slot action 1 |
| 0x8002 | u32 id, u32 state | 17× (ar_06 {0,0}, ar_08 {2,0}, ar_11 {10,0}, SP_04 {9,0}) | **set objective id's state** (FUN_00561330), e.g. fail it on a timer [I]. Every sample sets state 0 |
| 0x800A | none | mostly to target 0 (the controller), twice to 1000 | controller: if any player's health > 0 → level complete (`FUN_00486b60` in single player, then re-post route 10; route 8 in network games), then fill the results (`FUN_00488d80`) [C]. It is not an objectives check. Ours: the level ends at once and the next story level loads (the results page is not done); SP_00 sends it from list 66 after "you've completed the training course" |

### 3.2 Messages the objective nodes post (server → clients) [C]

All have route 5 and sender = owner (1000). The local player's controller (`FUN_004ac8b0`) passes
0x8052–0x8057 to its **client mirror** (controller+0xB8, a container with vtable 0x5EEB7C; handler
missing).

| msg | built by | payload |
|---|---|---|
| 0x8052 | FUN_0055fcd0 (0x24), FUN_0055fe50/ff30 (0x28), FUN_0055ffb0/560510/560a90/560ae0/55fab0 (0x2C), FUN_00560150 (0x34, kind 5), FUN_005606b0 (0x34, kind 7) | full description: [0] order, [1] id, [2] title, [3] desc, [4] kind, [5] state, byte [6] active, byte [6]+1 fatal, [7] marker id, [8] marker state; +[9] target, +[10] progress; kind 5: +[11] #status==1, byte [12] arrest flag; kind 7: +[11] #rescued, +[12] #casualties |
| 0x8054 | FUN_0055f5b0 (0x14) | state notice: id, state, byte active, byte fatal, marker, marker state |
| 0x8055 | FUN_0055f840 (0x1C) | the same + progress, target |
| 0x8056 | FUN_00560390 (0x24) | kind 5: + progress, target, #done, arrest flag |
| 0x8057 | FUN_00560920 (0x24) | kind 7: + progress, target, #rescued, #casualties |
| 0x8058 | FUN_0055e5c0 (0xC, route 0) | {a, owner, b}; the controller re-posts it with route b. Role [U] |
| 0x8015 | FUN_00561280 | fatal objective failed (section 2.1) |

Client side [C]:

* `FUN_0055e7d0` builds or replaces a light client node from a 0x8052 payload. Client kinds 0..9,
  including 3:
  * 0/1 → 0x34 bytes (+0x30 target);
  * 2, 3, 6, 8, 9 → 0x38 (+0x30 target, +0x34 progress);
  * 4 → 0x30;
  * 5 → 0x40 (+0x38 #done, byte +0x3C arrest);
  * 7 → 0x40 (+0x38 #rescued, +0x3C #casualties).

  It then sets state (+0x18), order (+8), texts (+8 method), active (+0x14 method), marker, and fatal.
* `FUN_0055e580` (0x8054 layout) and `FUN_0055e530` (0x8052 layout) find the client node by id and
  call `FUN_0055e4a0` (section 4).

---------------------------------------------------------------------------------------------------

## 4. HUD texts on changes (`FUN_0055e4a0(newState, msgActive, clientNode)`) [C]

1. Find the owner's player controller and its HUD (`FUN_004411e0(0x63BE80, owner)` → +0x74). Nothing
   happens without a HUD or a client node.
2. Header, always shown, with `FUN_004e3b00(hud, type 1, id, table 0)`:
   * newState 1 → 0x269 **"Objective Complete"**;
   * newState 0 → 0x3D7 **"Objective Failed"**;
   * anything else → 0x252 **"Objectives Updated"**.
3. Then the objective's **title** (client node +0x24), also type 1, if:
   * newState is 0 or 1, **or**
   * the client node was not active yet and the message says active. This is the "new objective
     revealed" case. [The client node is evidently read before it is updated: I]

Type 1 goes to HUD message queue B (2 entries; duration max(len·0.1, 2) s; HUD.md 3.8).

**No sound is played by this code.** No sound call exists in the objective functions [C, within
the export].

### Status drawing [C]

* `FUN_0055f3d0` (word):
  * state 0 → string 6 "FAILED", colour 0xFFFF0000;
  * state 1 → string 4 "COMPLETE", colour 0xFF00FF00;
  * state 2 → string 5 "INCOMPLETE", colour 0xFFFFFF00;
  * other → string 1 "OBJECTIVES", colour 0x00FFFFFF.

  A non-zero colour argument overrides it (not for "other").
* `FUN_0055f950`: on counter kinds, when the state is neither 0 nor 1, draw "%d/%d" (progress/target
  [I order]) in 0xFFFFFF00, or 0xFF00FF00 when progress == target. Otherwise draw the word.
* Text versions for lists: `FUN_0055f9b0` (word or "%d/%d"), `FUN_00560470` (kind 5, adds
  "\n" + "Arrested:" (0x9B) + count when the arrest flag is set), `FUN_00560a00` (kind 7, adds
  "\nRescued: n\nCasualties: m"; strings 0xF5 and 0x37F; the order is inferred from the right-to-left
  argument evaluation).

### End of level [C]

* `FUN_00488c80(results)` walks the client list. For every node with fatal clear (secondary) it
  counts total (+0x28) and complete (+0x24, node vtable +4 == 1).
* The results page `FUN_0048ca20` prints string 0x379 "Secondary objectives completed :" with
  "%s/%u" (single player only).
* Labels are 0xFF4DC7FF at x 0.06, values are white and right-aligned (flags 9) at x −0.06, scale
  0.8, and line step `[0x5EC53C]`.

---------------------------------------------------------------------------------------------------

## 5. Markers

### 5.1 Objective's own marker [C]

`FUN_00560f90` (client node, called every frame via `FUN_0055dd20` → node vtable +0x2C [I that this
is the slot]):

* Condition: the node is active, state == marker state (+0x1C), and marker id ≠ 999.
* Look up the marker entity (`FUN_004a2b70(0x67D718)`) and take its position.
* If it has a bounding box (`0x67D764`), lift it by the box height (y −= height; Asura's y is down).
* Draw with `FUN_004e6330(pos, colour = none → HUD colour, showDistance = 1)`.

`FUN_0055dd20` runs from the player render `FUN_004ac4b0` when the HUD's 3D pass flag is clear. It
also calls `FUN_00470b00` afterwards.

### 5.2 ENTI 0x800B, "objective marker point" [C]

* **Record object**:
  * `FUN_004dd650`, vtable 0x5F0F58, 0x34 bytes, type 0x800B;
  * defaults: attach 999, colour 0xFFFFFF, flags 1.
* **Reader `FUN_004dd8d0`**:
  * u32 version;
  * v1: 9 words = pos x,y,z; offset x,y,z; attach id; colour (0xRRGGBB); flags;
  * v0: 8 words without colour (white).

  The level records have version 1, 48 bytes with the id/type header.
* **Writer `FUN_004dd7e0`** writes v1.
* **Spawn `FUN_004dd710`**: posts message 0x12 (create, 0x24 bytes, route 2) carrying pos, offset,
  attach, colour and flags.
* **`FUN_004dd420` (create handler)**:
  * builds the live object `FUN_004dd2e0` (0x74 bytes, vtable 0x5F0F34);
  * +0x5C..+0x64 = offset, +0x68 = attach id, +0x70 = colour;
  * +0x6C bit0 = flags bit0 (**visible**), bit1 = flags bit1 [U], bit2 = flags bit2 (**use own
    colour**);
  * sets its position (`FUN_00443550`);
  * registers it in the marker table 0x67DD0C.
* **Drawn by `FUN_004e7fb0`** (HUD pass; not when the mission has failed):
  * every marker with +0x6C bit0;
  * colour = +0x70 if bit2, else the HUD colour;
  * `FUN_004e6330(pos, colour, 1)`. The off-screen arrow, distance scaling and line of sight are in
    HUD.md 3.10.
  * Flags seen 0..5. 5 = visible + own colour, as in ar_08's red 0xFF2828.
* **Messages** (the handler is missing): the standard engine meanings apply [I]:
  * 3 = enable/show (set bit0);
  * 4 = disable/hide (clear bit0);
  * 2 = destroy (root handler, SCRIPTING.md 0.4).

  SP_00 turns markers on with 3 and removes them with 2; ar_08's objective sends 4 to its marker on
  completion. The tannoy line "Follow the blue marker point on your screen" refers to these. Their
  colour is the HUD colour (blue) unless bit2 is set.
* Whether the marker follows its attach entity (+0x68) plus the offset is [U]. The position getter
  is generic (`FUN_004434e0`).

---------------------------------------------------------------------------------------------------

## 6. Objectives list drawing

### 6.1 `FUN_004e0de0` (HUD overlay; **no caller in the export, and hud+0x164 is only ever zeroed, so this is probably dead in retail**) [C]

* Shown while hud+0x164 > 0. It counts down by dt.
* "OBJECTIVES:" at (0.1, 0.25), scale de70·[0x5F16F0] (1.75 per HUD.md), white, flags 1.
* For each **active** client node, in list order, starting at y = 0.35:
  * Title at (0.1, y), scale de70·[0x5E7A80] (1.5), white.
  * y += [0x5ED880] (0.06).
  * Description wrapped in rect (0.2, y, 0.7, 0.8), scale de70·[0x5F1168] (1.25), colour
    0xFFFFFF00, flags 0x81.
  * Status via node vtable +0x30 at (0.725, y, scale de70·1.25, flags 1, colour 0), i.e.
    `FUN_0055f950`/`FUN_0055f3d0`.
  * Next y = pen y after the wrap + [0x5E473C] (0.05).

### 6.2 Page 0x1D (Tab; constructor `FUN_0048d6b0`, vtable 0x5EC758; draw = slot 2, 0x48D8E0) [partial]

Constructor [C]:

* base page (`FUN_0048bb20`, id 0x1D, 0x5E6B64);
* two "bird-Arrow-left.tga" arrow buttons at (0.03, 0.5) and (0.97, 0.5) (the second mirrored,
  arg 2), size 1.0 × 1.36, colour 0xFF4DC7FF, sharing state +0x2D4: page/scroll arrows;
* fields +0x228 = 0x70, +0x2C4 = 0x67, +0x2CC = 0x1B.

The draw method [C, disassembled from the bytes report 48903e86 dumped, 0x48D8E0..0x48DCF0]:

1. Set the page flags +0x110/+0x111. Take page+0x238 (the player controller) → +0xB8 (the
   client objectives mirror); return if there is none or the page is fading.
2. Font 0x671B08; scale s = screen width × [0x5EC540] (0.0008).
3. y = the panel header's bottom (FUN_00491010: the panel top 0.067 from FUN_00490D40 plus the
   header) + the scroll (+0x114) + [0x5EC53C] (0.05). +0x111 = scrolled (an arrow up).
4. Two groups: first the nodes with +0x16 set (fatal, primary), then the others. In each group
   first the nodes that are not complete, then the complete ones. Only nodes whose vtable +0x10
   says they show.
5. Before a group's first node: its heading, string 0x327 "PRIMARY" or 0x328 "SECONDARY", at
   x 0.1 (wrap to 0.8), scale s × 1.2, white, flags 0x81; y = the pen y after it.
6. Per node: the status text (vtable +0x34: "%d/%d" for a counter in progress, else the state's
   word; arrest objectives add "\nArrested: %d", FUN_00560470) right-aligned at x 0.9,
   scale s, flags 9, coloured by state: failed 0xFFFF0000, complete 0xFF00FF00, in progress
   0xFFFFFF00. The title (+0x24) on the same y at x 0.1, scale s × 1.2, 0xFF4DC7FF, flags 0x81.
   Only for a node in progress: the description (+0x28) below the title at x 0.2, scale s,
   0xFFFFFF00, flags 0x81 (in a clip rect from 0.2, 0.7 wide).
7. Next y = the lower of the status's and the text's pen y + 0.05; +0x110 = more below (an arrow
   down) when that passes the page's bottom (+0x84).

The page's left and right arrows are cells of the menu atlas (graphics/frontend/menus.asr, TTXT),
found by the name's hash (0x46B2E0); we drew them only when a loose texture had that name, so they
never showed. The menu texture cache now looks names up in every TTXT atlas first.

### 6.3 Arcade HUD counter (`FUN_004e26f0`) [C/U]

* Drawn only if the client list has at least one node.
* With flag `DAT_00614175` it prints "%s / %d" at (statsX, statsY) using a number formatted with
  "%d". The arguments are lost in the decompile; probably the first objective's progress/target
  [U].
* With `DAT_00614174` it shows the timer (`FUN_004e08f0`).
* With `DAT_00614176` it shows "Kills: %d" (string 0xCC).

---------------------------------------------------------------------------------------------------

## 7. To close the gaps (report-tool requests)

Dump vtables (16 slots) and the code (≥0x400 bytes) of:

* the containers: 0x5EFF34 (server), 0x5EEB7C (client mirror), 0x5F6D38 (container base);
* the server nodes: 0x5F6D50 (base), 0x5F6DA8, 0x5F6DE8, 0x5F6AA8, 0x5F6A68, 0x5F6B20, 0x5F6B98,
  0x5F6C10, 0x5F6C88, 0x5F6F18, 0x5F6E68;
* the client nodes: 0x5F6950 (base), 0x5F6EA8, 0x5F6EE0, 0x5F6AE8, 0x5F6A30, 0x5F697C, 0x5F6B60,
  0x5F6BD8, 0x5F6C50, 0x5F6CC8, 0x5F6D00;
* the marker: 0x5F0F34.

Priorities:

1. slot 1 of 0x5EFF34 (messages 4/5/0x8001/0x8002);
2. slots +0x20/+0x3C of each server kind;
3. 0x48D8E0 in full.

Floats to dump: 0x5E7A80, 0x5F16F0, 0x5F1168, 0x5ED880, 0x5E473C, 0x5EC53C, 0x5EC540, 0x5EC538.
