# Level scripting (the original's, from the executable)

Implemented in `src/game/Script.hpp` (stores, delivery, entities) and
`src/formats/asura/Logic.hpp` (records). What runs: timers (1), relays (11),
counters (13), ambient switches (14, matched to PHON emitters by their unique id), trigger volumes (0x14), type 0x1C, music cues (0x18); doors and
lifts (sections 5 and 5a), character activation and spoken-line orders (section 6).
Not yet: cutscene triggers (3, no cutscene player), effect emitters (10),
player 1's messages (section 7), the spoken lines' sounds and subtitles. Store ranges come from the executable at 0x5E577C (report 38): store
0 holds ids 0..29999, store 1 holds 30000..59999.


Address notes: the export has **no vtable data**. It also leaves out most methods that are
reached **only through a vtable**: no export function starts in the gaps between the listed
functions. Methods that cannot be seen are marked *(missing)*. Their behaviour is inferred
from callers, from sibling methods, and from the ENTI records in report 5111c758 (section
"entities"). Field offsets are on the C++ object (`this+N`).

## 0. Common entity machinery

### 0.1 Object model, registration, ids
* `FUN_00441a10` (vtable 0x5E56F8) is the root entity ctor. It sets `+4` = id (999 → takes
  the next id from counter `0x63BE2C`, which starts at 200000), `+8` u16 class type and
  `+0xC` bit0 = 0. It inserts the object into the hash table **0x63BE90** (buckets at
  `0x63BE90`, size `0x63BE94`, bucket = `id & (size-1)`).
* `FUN_004411e0(table, id)` looks an id up. It returns 0 for id 999 and **skips objects
  whose `+0xC` bit0 is set** (dead).
* `FUN_00440f10` / `FUN_00440eb0` (called by the factory 0x435C70 before each build) **only
  bump the "next free id" counters** (`0x63BE38` below 150000, `0x63BDE0` for 150000..199999,
  `0x63BE2C` for 200000+). They do no list registration.
* Other tables: **0x63BE48** holds "proxy"/presentation objects (ctor `FUN_004416b0`,
  vtable 0x5E5718). **0x63BE80** holds system objects (ctor `FUN_004409b0`, vtable
  0x5E569C; the per-player controllers `FUN_004abd80` are built this way). **0x63BE74** holds
  extra per-frame objects (particles and similar).
* The vtable slots that the code shows:
  * +0x00: scalar deleting dtor.
  * +0x04: Kill, a deferred delete (see 0.4).
  * +0x08: message handler `(msg*)`.
  * +0x0C: per-frame update.
  * +0x1C: periodic network sync (see 0.5).
  * Logic slots: +0x20 Enable, +0x24 Disable, +0x28 Trigger, +0x2C Trigger-2, +0x30 Reset/Kill,
    +0x34 Condition-1, +0x38 Condition-2, +0x3C Re-arm, +0x40 (volume) Inside-test.

### 0.2 Base logic entity `FUN_00446ac0` (vtable 0x5E5908), stream header
```
u32 baseVersion   // the writer FUN_004468a0 always writes 2
u32 enabled       // only present when baseVersion != 1; bit0 -> this+0x10 bit0
```
If the first word is **1**, the reader **rewinds** and consumes nothing: old records had no
base header. The enabled default in that case is unclear (Ghidra shows garbage), so treat it
as 0. A version-1 trigger stores its own enabled word (see 0.6).
**Constructing an entity never calls Enable (+0x20).** The bit is only copied, so the
"on enable" list is **not** sent for entities that start enabled.

### 0.3 Message handlers (`msg+0x10` = u16 type, `msg+0x18` = payload ptr, `msg+0x14` = size)
* Root `FUN_00441100`: on **2**, `FUN_00440cc0` calls vtable+4 (Kill), then sends message 2
  on to the entity's proxy (mode 2, see 0.5).
* Logic base `FUN_00446900`. It does nothing if `+0xC` bit0 (dead) is set.
  * **2** → +0x30, then clear enabled.
  * **3** → if disabled: +0x20, then set enabled.
  * **4** → if enabled: +0x24, then clear enabled.
  * **5** → if enabled: +0x28.
  * **10** → if enabled: +0x2C.
  * Other types are not handled (the function returns false).
* Trigger base `FUN_00448260`: on **0xE**, **even while disabled**, it calls +0x3C (re-arm),
  then sets enabled. **List A is not sent.** Other types go to `FUN_00446900`.
* 0xD, 6, 7, 0x8002, 0x8007 and 0x8014 are **not handled by any of the engine logic types
  above**, so they are meant for game-side classes (characters, movers, and so on). What
  was found:
  * 0x8007 (no payload): `FUN_004b8e10`. If the object's health float at its virtual base
    +4 is greater than 0, it calls vtable+4. Reads as "kill this object". *uncertain*
  * 0x8014 (20 bytes = vec3, f32, u32 flags): handled by the **player controller**
    `FUN_004ac8b0`, the handler of the 0x5EEB88 class. It turns the vector into a velocity or
    impulse on that player's character, using flags bits 0, 1 and 2 (bit0 = aim at a point,
    scaled by the f32). Reads as a push or launch of the player. *uncertain*
  * 0xD, 6, 7, 0x8002: not traced. 0xD and 6 share a branch in one game handler
    (`FUN_0049f280`), but that is an object-type switch, not this message, so ignore it.

### 0.4 Deletion
vtable+4 (Kill) defers the delete. `FUN_004413b0` runs at the end of each update pass. It
deletes every object with `+0xC` bit0 set, plus the queue at `0x63BDE8` (up to 16, filled by
`FUN_004410d0`), by calling vtable+0 with 1. So **message 2 = destroy the entity**: the
trigger base sends list D first.

### 0.5 Message creation and routing
* `FUN_0043f630(type, size, sub, buf)` takes a message from a pool and returns `uint m[8]`:
  * m[0] = route: a target id, or a small mode < 12.
  * m[1] = sender id.
  * m[2] = time (`0x61F89C`).
  * m[3] = 0.
  * +0x10 u16 type, +0x12 u16 subtype.
  * m[5] = size, m[6] = payload ptr, m[7] = flags.

  The defaults are 999/999.
* `FUN_0043fec0(m, free)` routes it.
  * **m[0] >= 12, a target id:** on a server or in single player (`0x63BD21` != 0), the
    message goes **synchronously** to `FUN_00441290`. That function looks the id up in the
    **entity table 0x63BE90** and calls its vtable+8 there and then. The message is then
    returned to the pool. With no entity, nothing happens. There is **no queue** in single
    player: `FUN_00440360` only drains in network games. A network client instead
    serialises the message (`FUN_0043da10`/`FUN_0043fa70`).
  * **m[0] < 12, a mode:** a jump table at 0x4401C4 (data not in the export). The modes
    that matter:
    * **mode 0** → `FUN_00440af0`: game-level handler, i.e. the function pointer at
      `0x63BD30` = `FUN_004def50`, passed in by `FUN_0043f330`. It handles 0x1A, 0x1B,
      **0x1C (`FUN_004685c0`, cutscene by index)**, 0x8015, 0x8065, ...
    * **mode 2** → `FUN_00441e50`: delivered to the **proxy object in table 0x63BE48 with
      the sender's id**, which is created on demand through `FUN_00441ae0`. Entities use
      mode 2 for presentation state: cutscene play (0x1E), sounds 0x20–0x29, enable/disable
      echoes. In this engine the "logic" object and its client-side proxy are separate.
    * Another mode (`*m = m[1]`) sends to the system object (table 0x63BE80) whose id is the
      sender.
* Single player calls `FUN_0043f330(net=0, server=1, cb=FUN_004def50, …, 4, …)` (the network-mode setup function that also calls `FUN_0043fb80`). That sets **`0x63BD21`=1** (authoritative) and **`0x63BD09`=0** (no
  network). It also sets `0x63BD40`=1000, so system objects (the player controllers, created
  per player by `FUN_00487100` → `FUN_004abd80` → `FUN_004409b0` → `FUN_0043ebd0(0)`) get
  ids **1000, 1001, …**.
* **Target 1000 = player 1's controller object** (class 0x5EEB88, handler `FUN_004ac8b0`,
  which handles 0x8014, 0x802D, ...). *Uncertain:* the direct-id path above only searches
  the entity table 0x63BE90, not 0x63BE80 where the controller is registered. I could not see
  how the original delivers SMSG messages addressed to 1000. For a reimplementation: send
  target 1000 to the player-1 controller.
* **999 = "nobody"**: the lookup refuses it. As a sender it means "no entity", for example
  cutscene events, which pass sender 999.

### 0.6 Stored lists (SMSG) and `FUN_00443cd0(listId, sender)`
* The loader `FUN_00436050` reads, when chunk version > 1, a u32 store index (0 or 1; more
  than 1 is refused). List count comes from the chunk header. Then come per-list message
  counts (u8), then per message:
  * u16 type, u16 size, u32 target, and the payload padded to 4.
  * In a **version 0** chunk, the size word is read and **thrown away** and no payload is
    read, so every message has size 0.
* Each message is stored as 12 bytes in memory. `FUN_004439e0` builds each message of a list
  with m[0] = target, m[1] = sender, copies the payload and posts it, in list order. That
  makes the messages synchronous and **re-entrant**: a message can trigger other lists
  before the next one runs.
* `FUN_00443d90` → `FUN_00443b50` frees a list, so it can never be sent again. It is used by
  the cutscene event's "consume" method, see 4.

## 1. Trigger base `FUN_004482f0` (vtable 0x5E5980). Base for types 1, 2, 13, 0x14, 0x1C
Stream after the base header:
```
u32 trigVersion          // writer FUN_00448430 writes 4
u16 listA  (+0x14)       // on Enable
u16 listB  (+0x16)       // on Disable
u16 listC  (+0x18)       // on Trigger (+0x28)
u16 listD  (+0x1A)       // on Reset/Kill (+0x30)
if trigVersion >= 3: u16 listE (+0x1C)     else listE = 0xFFFF
if trigVersion >  3: u16 pad (skipped)     // v3 is 10 bytes, NOT 4-aligned; v4 is 12 bytes
if trigVersion == 1: u32 enabled (bit0 overrides this+0x10 bit0)
```
0xFFFF = no list. The methods that can be seen:

| slot | fn | does |
|---|---|---|
| +0x20 Enable | `FUN_004484b0` | sets enabled, sends listA, then calls +0x3C (re-arm) |
| +0x24 Disable | `FUN_004484e0` | clears enabled, sends listB |
| +0x28 Trigger | `FUN_00448510` | sends listC (does not change enabled) |
| +0x30 Reset/Kill (msg 2) | `FUN_00448530` | sends listD, then `FUN_004469e0` = vtable+4 Kill and clears enabled |
| +0x2C | *(missing)* | **probably sends listE**: no visible code sends +0x1C, and the volume data fits this (see 0x14) *inferred* |
| +0x0C update | `FUN_004483a0` | if not dead and enabled: if +0x34() then +0x28(); else if +0x38() then +0x2C() |
| msg handler +0x08 | `FUN_00448260` | 0xE handling as in 0.3 |

All lists go out with sender = this entity's id (`+4`). The +0x0C slot is *inferred*: it is
a one-argument `fastcall`, and the entity update pass calls +0x0C (see 3).

## 2. Per type

### Type 1: timer (`FUN_00448150`, vtable 0x5E5B88, object 0x28 bytes)
```
[base hdr][trigger v4 12B] u32 version(1)  f32 duration(+0x20)  [if version>0] f32 remaining(+0x24) else remaining=duration
```
Data: ar_01 id 100047 is enabled, listC=0 and duration 0. ar_02 has 2.0/2.0, ar_03 has
277.5/277.5. The timer methods are *(missing)*. The likely gap is 0x4481C0–0x44821F, between
the dtor `004481b0` and the serializer `00448220`. Inferred behaviour:
* +0x34: while enabled, subtract the frame time (`DAT_0061f884`, the dt global used by the
  other per-frame code) from `remaining`. Return true when `remaining <= 0`. The base update
  then calls +0x28 → **listC**.
* After firing: probably disables itself, or stops re-firing. *Unknown.* Firing once per
  enable is the safe choice.
* +0x3C (called by Enable and by msg 0xE): `remaining = duration`.
* +0x38: false.

**Level start:** an enabled timer with duration 0 fires listC on the first update frame.
This is how ar_01 sends list 0, which sends msg 5 to music cue 100046. *Strongly inferred:*
there is no other source.

### Type 2 (`FUN_004485d0`, vtable 0x5E5BD8, 0x38 bytes)
```
[base hdr][trigger] u32 version(0)  6 x u32/f32 (+0x20..+0x34)
```
**No type-2 records exist in any level** (report: none among the 39 types). The methods are
*(missing)*. The six words could be a second box (interleaved min/max) or timing values. Skip
this type.

### Type 3: cutscene trigger (`FUN_004459b0`, vtable 0x5E5840, 0x24 bytes). **Not** on the logic base
Built on the root entity directly, so there is no base header and no enabled bit.
```
u32 version (writer FUN_00445c70 writes 4)
cstring name, NUL, padded to 4      (+0x10; names: "flythrough", "hwagshotdown", "doorexplode", "traffic 3"...)
if version != 0: u32 flags (+0x1C)  v1: flags &= 1   v2: flags &= ~4   (v0: flags = 1)
if version > 3:  f32 time (+0x20)   else time = 0
finally: flags bit4 = flags bit3
```
`FUN_00468590(name)` gives an index into the **cutscene** table `0x642BC8` (count
`0x642B3C`). Cutscene events live next to it (0x4674E0).

flags:
* bit0 = play at level start.
* bit1 = blocked.
* bit2 = paired with bit1 by `FUN_00445830`.
* bit3 = playing.
* bit4 = resume request.
* bit5 = stop instead of play.

Methods that can be seen:
* `FUN_00445790` (update, likely +0x0C):
  * If playing, adds dt to +0x20.
  * If bit0: clears it, and plays (`FUN_004456b0(1,0)`) only if the cutscene's own flags
    (`+0x40` bit3) allow autoplay.
  * If bit4: clears it and, while playing, restarts at the saved +0x20 (resume after load).
* `FUN_004456b0(flag, time)` (play): does nothing if bit1.
  * If bit5: stops the cutscene (`FUN_00463d50`).
  * Otherwise, if the cutscene is not resident (`+0x44`==0): sends msg **0x1E** (8 bytes:
    u16 index, u8 flag, f32 time) in mode 2 to the proxy, which loads and plays it.
  * Otherwise, unless it is already running (`+0x84`), calls the cutscene's vtable+8.
  * Then sets bit3 and stores the time.
* `FUN_00445830(bool)`: set → bits1 and 2 on. Clear → if bit2, bits 1 and 2 off.
* `FUN_00445870`: before saving, drops bit3 when the cutscene has ended (`FUN_00463d10`).
* The message handler is *(missing)*. SP_Menu's script sends 3 to its trigger 100005 at
  0 s, so messages 3 and 5 play the cutscene. *inferred*
* The cutscenes themselves (CUTS, CTAC, CTTR, CTAT, CTEV) and their playback:
  [CUTSCENES.md](CUTSCENES.md).

**Level start:** bit0 entities autoplay an intro cutscene on the first update, when the
cutscene allows it.

### Type 10 (`FUN_00454670`, vtable 0x5E6310, 0xB0 bytes): particle or effect emitter, not logic
Decoded and run: [EFFECTS.md](EFFECTS.md).
Root entity, not the logic base. `version` (4: 0x40 words; 3: 0x3F words, last word = 0).
The block holds:
* position, a direction or rotation and several floats;
* bools at +0x3C/+0x3D/+0x3F/+0x40/+0x51;
* an optional 16-char name (+0x41) looked up in the effect-template table `0x633600`
  (name at +0x48, probably `Misc\PcleTmps.asr`); without a name, an inline 0x48-byte
  template (colours, rates, and flags packed into a bitfield);
* 9 floats at +0x84;
* +0xA8, which is only read in v4.

At the end of the ctor it posts msg **3** (if `+0x3F`, starts on) or **4** in mode 2 with
itself as sender. That only tells its proxy the on/off state. When `0x63BD29`==0 (true in
single player), the factory also builds the proxy `FUN_00453900` (0xF4 bytes) with the same
id. Particles it spawns (`FUN_00454b80`, table 0x63BE74) update in `FUN_00454d70`, using
dt `0x61F884`. Takes part in scripting only through msgs 3/4/5 to its id.

### Type 11 (0xB): list switch / random list (`FUN_00447e10`, vtable 0x5E5B48)
Already documented by the caller. Data check: ar_10 = `2 1 | ver 2 | flags 1 | count 2 |
(list 9, en 1, w 1) (list 10, en 1, w 1)`. For version < 2 only bit0 of the entry's enabled
u16 is kept. Firing = `FUN_00447ff0`, almost certainly +0x28 (msg 5 while enabled):
* flags bit0 clear: send **every** enabled entry's list.
* flags bit0 set: pick one enabled entry at random, weighted (`rand % totalWeight`, using the
  game's random `FUN_00404a70`).
* flags bit1: the entry that fired is disabled.

No per-frame behaviour.

### Type 13 (0xD): counter (`FUN_00446ed0`, vtable 0x5E5A10, 0x28 bytes)
```
[base hdr][trigger v4] u32 version(1)  i32 initial(+0x24)  [ver>0] i32 current(+0x20) else current=initial
```
Data: SP_00 1/1, ar_11 5/5. `FUN_00446f80`, almost certainly the +0x28 override (msg 5):
**decrements `current`, then if +0x34() sends listC**. +0x34 is *(missing)*; it is almost
certainly `current <= 0` (or `== 0`). +0x3C (re-arm on Enable or msg 0xE) presumably sets
`current = initial`. *inferred*

Caveat: the base per-frame update also polls +0x34 and would call +0x28 again, so either
the counter overrides +0x0C or +0x34 only matches exactly 0. Recommendation: fire listC once
when a decrement takes it to 0, and ignore polling.

### Type 14 (0xE): ambient sound switch (`FUN_00447af0`, vtable 0x5E5B0C, 0x18 bytes)
```
[base hdr] u32 version(0)  u32 ambientId (+0x14)
```
Data: ar_03 100039 → 100012; SP_01 starts disabled → 100075. The object is added to list
`0x63C040`; `FUN_00447cf0(id)` finds a switch by its ambientId. The id is a **PHON** ambient
emitter id: the PHON loader `FUN_00439b00` (chunk tag 0x4E4F4850) stores records in hash
`0x6346F4`, looked up by `FUN_004278e0`.

When `0x63BD29`==0 the factory also builds the proxy `FUN_004466f0` (vtable 0x5E58F0). It
re-reads the record and **turns the emitter on (`+0x66`=1) when `enabled`, else off**.
Proxy methods:
* `FUN_004465f0(bool)`: emitter on or off.
* `FUN_00446630(vec3*)`: move the emitter.

The switch's own +0x20/+0x24 are *(missing)*. Presumably Enable and Disable send the on/off
state to the proxy, so **msg 3 = ambient sound on and msg 4 = off**. *inferred*

### Type 0x14: trigger volume (engine ctor `FUN_00446ca0`, vtable 0x5E59C0; built by the game factory `FUN_004dc200`, 0x4C bytes, virtual base)
```
[base hdr][trigger v4 12B]
u32 volVersion (0 or 1; the writer writes 1)
f32 box[6]   (+0x28..+0x3C)  = minX, maxX, minY, maxY, minZ, maxZ   (INTERLEAVED; checked against data)
u32 who      (+0x20)  bitmask, see below
u32 vflags   (+0x40)  bit0 = "currently inside" state (data: 0x10100; the other bits are unknown)
[volVersion 1] u32 entityId (+0x24)   (else 999)
```
(The decompile of the ctor drops the `who` word, but the serializer `FUN_00446df0` writes it
at this position, and the data fits.)

Sample: ar_02 100002, enabled, listC=0, listD=FFFF, listE=1, box x[-110.3,-105.8]
y[-4.125,0.53] z[-13.5,-9.085], who=1, vflags=0x10100, id 999. The 840 volumes all have
size 72.

Conditions:
* +0x34 = `FUN_00446d90`: "entered". If not inside and +0x40() is true, set inside and
  return true.
* +0x38 = `FUN_00446db0`: "left". If inside and +0x40() is false, clear inside and return
  true.

The base update gives: enabled and entered → +0x28 → **listC**; enabled and left → +0x2C
→ **listE (inferred)**.

+0x40 = `FUN_004dc280` (the game class). It tests bits 0..3 of `who` in order and returns
true on the first that holds:
* bit0: **any** object in list `0x67D7B4` (the player characters, *likely*) is inside the box.
* bit1: any object in list `0x67D9A0` (all characters / NPCs) is inside.
* bit2: **all** objects of `0x67D7B4` are inside (co-op "both players").
* bit3: the entity `entityId` (looked up in `0x63C340`) is inside.

Each candidate's position comes from its vtable (virtual base +4, slot 0). The box test
`FUN_0041ba50` is `min <= p < max` on each axis.

Related game classes on the same ctor: 0x801E (`FUN_004dc5d0`, plus u32; it **starts
disabled** if vflags bit0) and 0x8017 (`FUN_004dd030`, plus u32).

**0x8017, the follower zone** (vtable 0x5F0EE8, condition 0x4DD0A0): for every character
(list 0x67D9A0) whose current order is a follower (0xE) that is not released (+0x40 bit 1
clear) and whose position is in the box, it calls 0x535F40 on that order and holds: the
zone triggers (list C). 0x535F40 clears "following", sets the leader to 999, sets
"released", and makes the character say a line (0x2B for some character types, 0x27 for
others; not done). `who` is not looked at. SP_00: list 57 (the droid's arrest) enables
100178, Bellis's zone at the elevator; it sends list 65, which counts down 100181, whose
list 64 tells the objectives that "Lead Tek Judge Bellis to the elevator" is done. 100049
sends list 15 for the hostage (100045). Implemented (game::FollowerZoneEntity; the engine
releases the follower). Type 0x16
(`FUN_00447290`/`FUN_004dcaf0`) is a damage/force zone (box min/max interleaved at
+0x10..+0x24, applies a rate × dt to characters inside), not a list sender.

**Level start:** a volume that starts enabled with the player spawned inside fires listC on
the first update.

### Type 0x1C (`FUN_004476e0`, vtable 0x5E5A88, 0x30 bytes). One record in the whole game (SP_05 101282)
```
[base hdr][trigger v4] u32 version(0)  u32 value(+0x2C)  cstring text(+0x20) padded to 4
```
SP_05: lists all 0xFFFF, value 2, text "5_2". +0x28 = `FUN_004476a0`:
it calls `FUN_0056d180()`, **an empty function in this build** (probably a debug or console
hook that was compiled out), then sends listC. So in practice: trigger → listC.

## 3. Who runs the per-frame update, and what happens at level start
* Game frame `FUN_00487790` → `FUN_00441ec0`. When `0x63BD30` (the message system is up) is
  set, that function calls **vtable+0x0C on every object in 0x63BE90**, then on 0x63BE74,
  then runs `FUN_004413b0` (deferred deletes). The order is the hash bucket order (id &
  mask), so it is effectively arbitrary.
* `FUN_0043fcf0` → `FUN_00440f40` calls vtable+0x1C on every live entity every
  `_DAT_005e5240` seconds, on the server only. This is network state sync, not scripting.
* Level load `FUN_00486fc0`:
  * `FUN_00441de0` resets the entity tables; ids restart at 200000.
  * `FUN_0046d8c0` → `FUN_00438d60` reads the chunks (ENTI → factory, SMSG → `FUN_00436050`).
  * Then `FUN_00457780`, `FUN_00548ef0` (registers 0x8005 spawn groups, links characters)
    and `FUN_00512d90` run.

  **None of them sends a list or messages the entities.** Every `FUN_00443cd0` call in the
  export passes a field (entity lists, the character death list at +0x63C in
  `FUN_004d0cd0`, an AI list `FUN_00451170`, cutscene events). None passes a constant, so
  **there is no "level start" list**.
* So the level script starts through:
  * (a) type-1 timers that start enabled, fired by the first update (duration 0 → frame 1);
  * (b) volumes that start enabled with the player already inside;
  * (c) type-3 cutscenes with the autoplay bit, whose cutscene events then send lists;
  * (d) game-side objects (characters' death lists and so on).

  Entities that start enabled do **not** send listA.

## 4. Cutscene events and sender 999
The cutscene event factory is `FUN_00467a70`. It tries `FUN_00563240` first, which handles
event types 1000, 1001 and 1002. These type numbers are **not entity ids**: they are CTEV
event kinds.
* Kind **1001** (0x3E9): a 0x30-byte object, base `FUN_00467790`, vtable 0x5F7014. Its
  `+0x2C` u16 list id defaults to 0xFFFF.
* Its fire method `FUN_004674e0` sends the list with **sender 999**, then sets `+0x24`
  (fired).
* `FUN_004674c0` frees the list (`FUN_00443d90`) and sets the id to 0xFFFF, so a cutscene
  list can run only once.

Because the sender is 999, the lists cannot be traced back to an entity, and messages that
reply to the sender go nowhere. In a reimplementation: when the cutscene timeline reaches a
1001 event, call `sendList(id, 999)`.


## 5. Movers: doors and lifts (ENTI 0x13)

Engine component 0x44F3B0 (class 0x13) inside the game wrapper 0x4B5110.
Implemented in `AssetBrowser::moverMessage` / `updateMovers`.

* Record (reader 0x44F790, version 4 in the data): closed position, open
  position, travel **time** in seconds, flags, nine sounds (version 1+), a
  counted list of linked mover ids (2+), a counted list of portal ids (3 is
  read and dropped, 4 kept). Version 0 clears flag 8; below 3 forces flag
  0x10 on and 0x20 off. Then the placement block and the 40-byte model block,
  whose last word we take as the count of (u16 event, u16 list) pairs that
  follow (ours: inferred from the layout; the report prints the counts).
* Flags: only bits 0-5 count (the data's high bits are uninitialised):
  1 locked, 2 open, 4 moving, 8 tried while locked, 0x10 portals follow the
  door, 0x20 portals open.
* Messages (0x44FF70). A first copy of 3, 4, 0xB or 0xC is re-sent to every
  linked mover and to itself; the copy does the work:
  * 3 open: locked → "denied" (sound 8); else, if not open, open and move,
    event 5.
  * 4 close: if open, move, event 7; open cleared.
  * 0xB lock: locked; an open door starts closing (event 7).
  * 0xC unlock.
  * Nothing opens a door on approach and nothing closes it by itself.
* Motion (0x44FB20): linear, a full trip in `time` seconds. Arriving open
  fires event 6, closed event 8. A closing door that overlaps a living
  character goes back to open and keeps trying (test against the box it
  fills when closed: our reading).
* Sounds: 0-2 open start, loop, stop; 3-5 close start, loop, stop; 6 lock,
  7 unlock, 8 denied; 3D, range 30. The loops are not played yet.
* Solid: the original moves the door's own collision; ours pushes bodies out
  of the door's box as it stands.
* The player opens and closes a door with Action (section 8) only when the
  door is usable: bit 0 of its object flags (wrapper +0x28). The constructor
  (0x4B4E60) sets the bit; the object-flags reader (0x4B7510) then reads a
  u32 count from the record, right after the portal list, and a flags word
  when the count is 1 or more. A count of 0 clears the bit, and flags with
  bit 0 set bring an 11-word block after them. No door in SP_00 or SP_02 has
  room for that block (their placements follow two or three words later),
  so none of them is usable: the level script opens and closes them (in
  SP_00, door 100011 closes and locks behind the player, list 18). The test
  sample (count 2, flags 0x12F720) shows the shape.
* Not yet: portals (a closed door hiding the rooms behind it).

### 5a. Lifts (ENTI 0x15)

Built by the game factory (0x551530 case 0x15 → 0x4B5B70): class 0x4B5920,
0xB4 bytes, vtable 0x5EF494. Its part at +0x7C is a **path follower**
(engine class 0x15, constructor 0x450500); messages go to the path first
(0x4B5B30 → 0x450DF0), then to the object base (0x4B8E10). Implemented in
`game/LiftPath` (src/game/Lift.cpp) and `AssetBrowser::updateMovers`.

* Record: id, type, the lift's own u32 (0), then the path (reader 0x450910):
  u32 version (2 in the data). Version 2: u32 stop count, f32 speed, u32
  flags, u32 target stop, f32 position, f32 previous position, f32 timer,
  three sound ids, then count × (x, y, z) stops, data space. Version 1 has
  eight words: count, speed, flags, target, position (also the previous
  one), three sounds; no timer. The object block and the placement follow.
  SP_00's lift 100169: two stops, (−5.533, 14.25, −12.12) at the bottom and
  (−5.533, 9, −12.12) at the top, speed 1, flags 1, target 0, position 1,
  sounds 506 507 508; placed at stop 1.
* Position is a stop index, fractional between two stops. The point is the
  straight line between the two stops around it (0x4506B0).
* Flags: 1 enabled, 2 moving, 4 back and forth by itself (when it stops, it
  heads for the other end, 0x4507E0).
* Messages (0x450DF0): 3 enable, 4 disable, 5 head for the other end (when
  enabled), **0xD** head for the stop in the payload's u32 (clamped to the
  last); "moving" is set only when the lift is not already there. 0x15
  resets it (a virtual call).
* Motion (0x450BC0, every frame): when enabled and moving, the position
  moves towards the target at `speed / length of the current segment` stop
  indices a second (0x450760 keeps 1 / length per segment, 0x450670 scales
  it by the speed), so `speed` is units a second; arriving clears "moving".
  The scene node is moved to the path's point. A lift meant to move that has
  not moved for a second (its node is blocked) sends itself 0xD back
  towards the stop it came from.
* SP_00: list 58 (the top button) sends 0xD 1, list 62 (the bottom
  trigger) 0xD 0, lists 60 and 61 also 0xD.
* Ours: the model is placed at the path's point and moved with it; it is
  not in the level collision, so whatever stands on it (the player and
  characters) is held on its top (a ray down onto the lift's own
  triangles). The three sounds play as it sets off, once a second while it
  runs and as it stops (inferred: what plays them is not traced). The lift's
  walls do not push bodies yet. Most levels place a lift's model away from
  the path's point (the report's lift section; their saves hold the
  point): the model is moved onto the point at the first step, as the
  original's per-frame move would.

### 5b. Buttons (ENTI 0x17) and animated placed objects

Built by the game factory (0x551530 case 0x17 → 0x4B8180): class 0x4B7EC0,
0xA8 bytes, vtable 0x5EF640, on the placed-object base 0x4B79D0. Its part
at +0x8C is a **switch** (engine class 0x17, constructor 0x452E20).
Implemented in `src/engine/PlacedAnims.cpp`.

* Record: id, type, the own u32 (skipped by 0x4B80D0), then the switch
  (reader 0x4530B0): u32 version (skipped), f32 a timer (100; the update
  0x452F80 counts it up and caps it, the press sets it to 0), u32 a word
  (505 in SP_00: read as the press sound, inferred), u32 (0), u32 flags,
  u32 two u16 lists (low: the press list, high: a toggle's second list).
  Then the object flags (0x4B7510: count 1, flags 0), a skipped word, the
  object block (0x4B8D70) and the placement.
* The placement's model block (0x4513B0) keeps four words: the rigid
  mesh's hash and three more that props leave 0. The buttons fill them:
  the hash (`asura::textHash`) of a multi-part model's name ("door_button")
  and of the clip it starts in ("door_button_off"); the fourth (0xE31CDF29)
  is not identified. Our decoder used to want those words 0 and so dropped
  the buttons: SP_00's lift buttons were not drawn.
* Flags: 1 enabled, 2 pressed while disabled, 4 toggles, 8 the toggle is on.
* Messages (0x4531E0): 3 enable, 4 disable, 5 press, 0xF press a toggling
  button that is off, 0x10 one that is on, 0x15 reset. Others go to the
  base (0x4B8E10 → 0x451AF0): **8 plays a clip** (0x451110; payload: u32
  the clip's name hash, a word not identified, u32 0, f32 0.2: read as the
  blend time); 2 sends the event-3 lists and removes the object.
* Press (0x452FB0): enabled → timer 0, then a toggling button alternates
  its two lists, any other sends its press list; disabled → flag 2 only.
* Use: kind 1 "use" while enabled; Action presses it (section 8).
* SP_00: button 100173 (in the lift) sends list 60: lift 0xD 0 (down) and
  message 8 "door_button_on" to itself; 100175 sends list 61 (0xD 1, up).
* Ours: the start clip loops, a clip from message 8 plays once and holds;
  the model is lit once, at its placement; the use ray hits its box.
* Clips are looked up by name hash, the level's own file first (SP_02 also
  holds a "door_button_off"; the original loads only the level and the
  shared files). Each candidate that is refused is logged with why (not
  decoded, or its track count against the bones), and the first pose's box
  size is logged: the user saw the button drawn as a long spike, and
  SP_00's "door_button_on" (7 tracks in the report) was not found in play.
  It is found and played now; the user expects a pressed button to light
  up, which nothing we do yet shows. The log dumps, once per clip, each
  bone's pose at the start and the end and its triangles' materials, to
  find what the original changes (a part moved into view, or a material).
* Pickups (ENTI 8, docs/FORMATS.md) draw their multi-part model the same
  way, without a button part; only these two types do (a looser model-block
  test had turned ar_01's Law Rod pickup into a plain animated object).
* `hobo` chunks (22 in 9 files; read by 0x551EB0 into a table of up to
  20 entries, 0x4EA120) hold a multi-part model's bounds: v0 is {u32 the
  model name's hash, f32 x 3, f32 x 3, 3 x 0}; SP_00's is door_button's.
  Not used yet.

## 6. Characters (ENTI 0x8001), handler 0x4D0830

* 3 activate: until then an NPC has no AI, does not speak and does not move.
  Also sends the NPC's own "activated" list (not read yet). 4 deactivates.
* 0x8008 {u32 line, f32 time} and 0x8009 {u32 line, f32 a, f32 b, f32 time}
  queue order 5, "say a line" (order fields +0x50 line, +0x48 a, +0x4C b,
  +0x38 time): stand, face the target (the player, 1000), say the line
  once, finish after the time (default 5). The line is speech 24000 + line
  and string `line` of the "scripted" table (misc\l_text\scripted\s_En.asr):
  the scripted-text loader 0x518210 preloads, per level, exactly the speech
  ids 24000 + n of that level's lines (level 0: 24161..24189 for SP_00's
  lines 0xA3..0xBB, plus 24000..24044), and the speech resources there are
  named after the level's scripted dialogue. We stand and face the player
  and play the line with its subtitle as the order is queued, at full
  volume (inferred: the order's own code is not in the export; what a and b
  do is unknown).
* 0x8007 kill. 0x8003 queues an order by type, 0x8004 changes faction
  attitudes (hostile or friendly), 0x8021 damage: not implemented.
* 0x8005 goes to 0x54ADB0, which calls 0x549340: when the order stack holds
  more than one order, the top one is dropped (0x5356B0) and the one under
  it starts again (0x5484B0 or 0x5485C0). With one order it does nothing.
  Implemented (engine/NpcOrders.cpp).

## 6a. NPC orders and the AI block

* Every NPC's AI keeps a **stack** of orders (a singly linked list at AI
  +0x4AC): 0x5364D0 pushes on top, 0x5356E0 reads the top, 0x5356B0 pops it.
  The top order is what the NPC does. 0x5490E0 pushes an order and starts
  it; if the stack is empty it pushes a type 3 order first.
* The factory 0x5473F0 builds an order by type, 0..0x27 (40 classes; their
  vtables, from the constructors: 0 0x5F4B0C, 1 0x5F4B24, 2 0x5F4B3C,
  3 0x5F4D1C, 4 0x5F4B54, 5 0x5F4B6C, 6 0x5F4B9C, 7 0x5F4B84, 8 0x5F4BB4,
  9 0x5F4D04, 10 0x5F4BE4, 11 0x5F4BFC, 12 0x5F4F38, 13 0x5F4F68,
  14 0x5F4C14, 15 0x5F4C2C, 16 0x5F4C44, 17 0x5F4C5C, 18 0x5F4C74,
  19 0x5F4C8C, 20 0x5F4CA4, 21 0x5F4F80, 22 0x5F4F98, 23 0x5F4CBC,
  24 0x5F4BCC, 25 0x5F4CD4, 26 0x5F4F50, 27 0x5F4E04, 28 0x5F4DD0,
  29 0x5F4FB0, 30 0x5F4DB0, 31 0x5F4D3C, 32 0x5F4D60, 33 0x5F4EDC,
  34 0x5F499C, 35 0x5F4FC8, 36 0x5F4FE0, 37 0x5F4CEC, 38 0x5F4EBC,
  39 0x5F4F00). Slot 3 (+0xC) reads the order's data; the readers are not
  in the export, so the report dumps their code.
* Order 5, "say a line" (constructor 0x533160, writer 0x533230): fields
  +0x44 target (default 1000, player 1), +0x48 a (default 4), +0x4C b
  (default 5), +0x38 c, +0x50 line (default 0x29C = 668, one past the
  "scripted" table); the constructor also sets the AI's byte +0x315. Saved
  as {3, flags (bit 0: +0x40), target, a, b, c, line}. 0x8008 {line, c} and
  0x8009 {line, a, b, c} build one and push it. SP_00 sends a = 150 or 100,
  b = 1, 2, 4 or 5 and c = 1 or 0.5: what a and b do is not known. Ours:
  the line plays with its subtitle when the order reaches the top, the NPC
  faces the player, and the order ends when the line has finished
  (inferred; an earlier round also waited c seconds, which made SP_00's
  lecture slower than the original's).
* The level gives each NPC its starting stack in the AI block of its
  record, read by 0x549380 (formats/asura/CharacterAi.hpp has the layout):
  version 11 or 12, a gate word, 62 words of fields, then lists whose
  counts are among those fields, then the orders, each {u32 type, data}.
  They are pushed as read, so the last one is on top.
* Order data, from each class's reader (slot 3; code in the report's order
  table). Most readers are a bare `ret 4`, so those orders carry no data:
  0, 2, 3, 4, 6, 7, 8, 9, 12, 13, 15 to 22, 24 to 27, 29, 32, 34 to 39.
  The rest: 1 six words; 5 version 3 {flags, target, a, b, c, line} or
  version 2 (five words, a fixed at 4); 10 version 0 + ten words; 11
  version 0 + {w0, count, w2, w3, w4} + count points; 14 one word; 0x17
  version 1 + 13 words or version 0 + 9; 28 version 0 + {count, three
  words} + count points; 30 version 1 + 31 words; 31 version + one word
  when 0; 33 version 1 + two words or version 0 + one. The points of 11 and
  28 are level positions (SP_00's first judge stands at data (2.35 -0.01
  2.02) and her three points lie around her at the same height): a route.
* SP_00's starting stacks (bottom first, from report cdb46658):
  * 100184 (the judge by the helmet): 3, say 179, 178, 176, 175, 174, 173,
    3. 0x8009 pushes "Morning Dredd" (180) on top of the 3; list 68 (after
    the helmet) drops the 3 and he talks the player through 173..179.
  * 100183 (the first judge): 15, route 11 (three points), say 162, say
    161, 15. List 47 (the doorway) drops the top 15: she says 161 ("Morning
    Dredd, glad you could make it...") and 162 ("Let's head over to the
    Lecture Hall"), then walks the route round the corner.
  * 100118 (the arrest training judge): 3, say 185..181, 3; list 44 drops
    the top 3.
  So orders 3 and 15 hold the NPC until 0x8005 drops them (inferred from
  how the script uses them; their updates are not traced).
* Ours: say orders as above; route orders walk their points in turn at the
  rules' walking speed and end at the last point; other orders keep the
  NPC where it is. What w0, w2..w4 of order 11 mean (0.5, 3, 0, 0.25 for
  SP_00's judge: perhaps a speed or how close to get to each point) is not
  traced, and the NPC does not wait for the player. It turns towards each
  point at the turning rate and walks only while facing within a radian
  of it (ours). Order 11's constructor keeps the AI's +0x248 and its
  destructor puts it back, and 0x5325D0 / 0x538290 step an index at AI
  +0x254 through +0x24C points on an arrival event (type 4), wrapping to
  0 when AI byte +0x258 is set and otherwise stopping at the last: the
  route is followed by the AI's movement layer (not traced further).
* Arrest and death lists: a character's record names the lists it sends
  when arrested or killed (docs/FORMATS.md, character tail). SP_00's droid
  (100164) sends list 57 on arrest: 3 to 100178, 3 to Tek Judge 100017, 4
  to 100225, 3 to timer 100256 (list 9 after 2 s: 0x8003 to 100118, then
  timer 100262 and list 8, "Perfect! ..."), 2 to marker 100165.
* The character's starting flags are the word before the u32 4 that
  precedes the AI block. Bit 2 (4) is the active flag at +0x5D4 that
  messages 3 and 4 set and clear. SP_00: judges 12 or 13, the serving
  droid and the first Tek Judge (100225) 5, holograms 0, the second Tek
  Judge (100017) 9. 100225 and 100017 stand in one place and list 57 sends
  3 to 100017 and 4 to 100225: ours draws only active characters
  (inferred from that swap; what the original does with an inactive one's
  model is not traced), and only active ones can be shot, challenged or
  used.
* Order 5's update measures the distance to its target and compares it
  with a (+0x48): farther, it sets the order's state to 0x36, nearer to 8
  (what those do is not traced). SP_00's first judge's lines carry a =
  3.5, the helmet judge's 150, the arrest judge's 30; 0x8008 leaves a at
  the constructor's 4. Ours: farther than a, an active, friendly NPC walks
  straight to the player (stopping at walls and ledges) and speaks once
  within a, or after 8 s.
* Message 3 to a character fires its event 0 and restarts its current
  order (0x54ADB0); message 4 fires event 1, takes it out of the list at
  0x67D67C (0x4D01B0) and clears its active flag (+0x5D4 bit 2). SP_00
  sends 4 to its first judge (list 0, trigger 100244, by the lecture hall)
  and never 3, so her orders run without message 3: ours runs every NPC's
  orders whether or not it is active.
* SP_00's line loader preloads lines 161..189, but the script sends only
  163..169, 180, 187, 188 and 189 (174 is a tannoy): 161, 162, 173..179
  and 181..185 are in the NPCs' starting stacks (above).
* 0x8005 in SP_00: list 47 (trigger 100152, the doorway by the first judge)
  sends it to 100183, the judge who walks Dredd to the lecture hall (her
  template is FollowRoute); list 68 sends it to 100184 after the helmet is
  taken.
* NPCs never greet the player by themselves; they make random remarks
  (female lines 0xC3-0xC9, male 0xCA-0xD0): not implemented.

## 7. Player 1 (1000), handler 0x4C7910

Every message goes first to the objectives object (handler not in the
export; docs/OBJECTIVES.md). 5 completes the kind-4 objective whose trigger
entity sent it, 0x8001 {id} activates an objective, 0x8002 {id, state} sets
its state (inferred, run by game/Objectives); 0x800A is the controller's
"level complete if a player lives", not an objectives check. 0x800B
(HUD parts), 0x8011 (HUD text), 0x8014 (push) and 0x803D go on to the
controller. 0x800B sets the HUD's part flags (0x4E0C50, docs/HUD.md).
0x8011 hands its three words to FUN_004E3B00; the decompiled call reads
them as {type, string, table}, but SP_00's only one is {0x25E, 0, 0}, and
string 0x25E is the medi-pak tutorial text ("Medi-paks allow you to
automatically recharge your health bar..."), so we take {string, type,
table}: type 0 (queue A), table 0 (the main string table). The report lists
every 0x8011 read both ways. 0x8014 and 0x803D are not acted on yet.

## 7b. Props (ENTI type 7)

* Built by 0x5511C0 (0x8C bytes) on the placed-object base 0x4B79D0, the
  tannoy's base too; vtables 0x5EF5BC, 0x5EF59C, 0x5EF58C. Its message
  handler 0x4B8E10: 0x8007 calls the health part's slot 1 (the death)
  while health is above 0; 0x8021 and 0x803A go to their own methods;
  anything else to 0x451AF0: 2 sends the object's event-3 lists (0x451170)
  and removes it (0x440CC0: shut down, then post 2 to the engine), 8 {four
  words} sets something (0x451110).
* SP_00 list 19 (when Dredd takes his helmet) sends 0x8007 to 100061, the
  helmet prop. The death method is not in the export; the helmet vanishes
  in the original, so a destroyed prop is taken out of the view and the
  collision (engine/NpcOrders.cpp; inferred). The report dumps 0x5EF59C and
  0x5EF58C for the death's own code.

## 7c. Breakables: moving targets (ENTI 0x8007) and FRAG sets

* **Moving targets** (0x8007, 0xAC bytes; factory 0x4B1C50, class 0x4B1730
  on the placed-object base). SP_00's firing range has four (100088,
  100090-92), each with mesh 0xFDD61EAB and health 20 (the float after the
  rotation). Record, from byte 8, in the order the save writer 0x4B1FF0
  keeps it: version 1, mode, the point it heads for, the last point
  reached, the point count, a word, five words (four -999.9, one not
  identified), then per point x, y, z and a speed; then the placed-object
  block. Update 0x4B1D20: mode 1 moves towards the current point at that
  point's speed and stops (mode 0) there; mode 2 goes round the points.
* **Death** (0x4B1CD0): the event-3 lists (0x451910), health 0, then the
  replacement model from the mesh's FRAG set (0x4511C0); with none the
  object removes itself (0x440CC0). SP_00's lists 33-36 are those event-3
  lists: 0x800E 1 to the dead target, the range gate closes, the marker
  goes, a counter steps.
* **FRAG sets.** A mesh's SHAP may end in a FRAG key (SHAP flags bit 4;
  0x46A4D0 keeps it). The set (docs/FORMATS.md) lists entries: flag 2 marks
  the model the object turns into (0x41F9A0); every other entry throws
  `pieces` copies of its mesh (0x41F9E0), from its offset (flag 1) or a
  random point in the SHAP's bounds, pushed along the offset's direction
  (straight up when it is 0) plus a random part, x 2 x the scale (1, from
  the engine's 0x8007 handler 0x4B15B0).
* **Ours** (engine/Breakables.cpp): shots hit the object's box and take the
  player's gun damage; only targets and props whose mesh has a FRAG set
  take shots (a prop without one would vanish); 0x800E n sends a target to
  point n (mode 1) and 0x800F stops it (the target's message handler is not
  in the export); the pieces fall, spin and rest on the floor and stay. A
  broken solid prop's replacement stays solid. From the report: the random
  scale 1e-5 (rand % 100001), a piece with no bounds starts within +-0.2
  (0x5E47A0 0.4, 0x5E4758 0.2), the push gets +-0.3 per axis (0x5E4840 0.6,
  0x5E483C 0.3), a target has arrived within 0.1 squared (0x5E44E4).
* The first build read the key from before the path and got the path's
  first letters ("obje"), so the report's counts of props per FRAG set were
  wrong; the key is the SHAP's last word, read after the path (0x46A4D0
  reads it last). SP_00's one FRAG set (0xADD1D53E: a replacement and three
  pieces) is likely the targets'; the next report shows which meshes name it.
* SHAP and FRAG are in the resource index's tags (they were not, so the
  first build of this loaded none).

### Item spawners (ENTI 0x801C)

Each puts its item (a gun, by the pickups' kind table) at its position.
Inferred from SP_00, where only the shotgun and Law Rod spawners receive
message 3 (lists 87 and 90, which also play the stage's tannoy line, open
its range gate and show its marker) while the Lawgiver spawner receives
nothing: a spawner that some stored list sends 3 waits for it, any other
places its item when the level starts; 3 makes a waiting item appear. The
engine draws the item by the multi-part model in the gun's own file that
is not the first-person one, else as a box (ours). Respawning after the
item is taken (the 30.0 the constructor sets, likely seconds, used in the
deathmatch levels) is not done.

A spawner's item is also a placed model, so the spawner's handler hears a
message before the placed-model handler (which otherwise took message 3
and ignored it: the play-test's shotgun and Law Rod never appeared).

The point is above the table (SP_00's Lawgiver 0.8 above the marker on the
table top), and the user's play-test of the original shows the gun lying on
it: ours drops each spawned item onto the first surface below its point,
within 3 m, once the level's collision is built, and moves its model so its
lowest point rests there (`restSpawnedItems`). Taking it uses the original's
reach (the 0x802C handler and its player twin): nearer than 1.25 (0x61572C)
across the floor, and no more than 0.1 below the feet (0x5EFF0C) or 2.5
(2 x 1.25) above them.

## 7a. Tannoys (ENTI 0x8016), Control's voice

The 0x8016 entity (constructor 0x4B8370, reader 0x4B86B0, handler
0x4B8500; long taken for pickups) is a tannoy: a line of speech with
subtitle. Record (after id, type, version): v4 {u32 line, f32 a0, a1, b0,
b1, u32 bits: 1 a on, 2 b on, 4 flag c, 8 playing}; v3/v2 spell the flags
as words; v1 {line, a on, a0, a1}; v0 {-, a0, a1} with line 0x150
(formats/asura/Tannoy.hpp).

* Message 3: unless already playing, set playing and post 0x8067 (to its
  own id, routing 2) with {line, a on, a0, a1, b on, b0, b1, c}. Message 4:
  if playing, clear it and post 0x806C {line}. "Playing" stays set after
  the sound ends, so a tannoy speaks once until stopped.
* The line is speech 22000 + line and string `line` of the "tannoy" table
  (misc\l_text\tannoy\t_En.asr). The tannoy loader 0x515890 preloads per
  level the speech ids 22000 + n its tannoys use: level 0 (SP_00) 22094..22122
  and 22171..22175, which are `...\scripted\00_training\...
  justice_dep_control_scripted00_*`: Control guiding Dredd through
  training, the "helmet" sequence. SP_00 starts them from its script (lists
  6, 21, 42, 43 send 3 to 0x8016 entities).
* The 0x8067 handler is not in the export, so the meaning of the two
  distance pairs and flag c is open. We play the sound at the tannoy with
  the "on" pair as near / far distances (full volume within near, silent
  beyond far), else at full volume, and post the line as a type 3 subtitle
  (inferred). The report's executable section dumps the tannoy vtables.

## 8. Use / Action (0x4AE100, 0x4AB6F0, 0x4E1360)

* Every 0.1 s the controller casts a ray 2.0 units long (0x5EFE50) from the
  eye along the view; the first entity it meets gives the prompt: its "use
  kind", an index into the string-id table at 0x5F10E4 (report dc715c23):
  1 0x222 use, 2 speak, 3 follow, 4 stay, 5 open, 6 close, 7 arrest,
  8 medical attention, 9 0x22A press and hold, 10 0x237 swap secondary
  weapon, 11 0x26A swap weapon, 12 0x28C "Door Locked", 13 and 14 0x229.
* Filters: 8 hidden at full health, 7 hidden when arrests are off for the
  game type; the prompt clears when the ray meets nothing.
* Action (press, or held for 9-11) sends 0x803A to what the same ray meets,
  prompt or not; the object's use method runs. Doors: 0x4B51F0, close if
  open, else open (locked: the denied sound).
* The getters (vtable slot 7), read from report ec6f61cc's code bytes:
  * Door 0x4B5250: 0 unless the wrapper's "usable" bit (+0x28 bit 0) is set
    (section 5: none of SP_00's doors has it); then 12 "Door Locked" when
    locked, 6 "close" when open, else 5 "open".
  * NPC 0x4CF560 (report 622456b4): 0 unless active (+0x5D4 bit 2) and
    alive; a follower (order 0xE, not released) gives 3 "follow", or 4
    "stay" while following; 0x548010 gives 14 and a medic (0x547FF0) 8 and
    a one-shot service order (0x5480A0, order 0x27) 13, all "get medical
    attention"; a perp who gave up or is held (0x546E70 / 0x546DF0) gives
    7 "arrest" unless +0x338 bit 4 is set; else 0. **No NPC ever offers
    "speak"**: what an NPC says comes from the level script (0x8008/0x8009).
    Its use method 0x4D1420 runs the same tests: follower → toggle follow
    (0x547F30), medic → medical aid (0x548040), ...
  * One placed-object family (vtable 0x5EF640, the buttons, ENTI 0x17,
    section 5b): kind = bit 0 of its switch's flags (1 "use"); use calls
    0x452FB0, the press. The other placed-object
    vtables have empty use methods.
* NPC reply lines (0x535930..0x535F40, the speech ids the decompiler lost;
  each call picks one at random): {0x280 0x283} {0x26F 0x101 0x273}
  {0x101 0x102} {0x101 0x102 0x260} {0x299 0x29A 0x29B}
  {0x28B 0x28D 0x28F 0x290 0x291} {0x276 0x283} {0x274 0x103 0x104 0x277}
  {0xFB 0x261 0x263 0x264} {0x271 0x272} {0x271 0x272 0x159} {0x297 0x298}
  {0x28C 0x28E} {0x282 0x284} {0x275 0x106 0x281} {0x262 0x266 0x270}
  {0xFC 0xFD 0x265} {0x115 0x292 0x293} {0x285 0x286 0x287 0x10E}
  {0x278 0x279 0x105} {0x27A 0x27B 0x27C} {0xFE 0x267 0x268} {0x269 0x26A}
  {0x116 0x294 0x117} {0x288 0x110 0x289} {0x107 0x108} {0x109 0x10A 0x27D}
  {0x26B 0x26C 0x26D} {0x26E 0xFF} {0x295 0x118 0x296} {0x111 0x28A 0x112}
  {0x27E 0x27F}. Which reply each call is (follow, stay, ...) and the speech
  id → sound mapping are still to be traced. Medics (order 0x11) and the
  NPC's reply are not done.
* Followers (order 0xE): the use method calls 0x547F30, which hands the
  user to 0x535810 when the top order is 0xE. Unless the order's +0x40 bit
  1 ("released") is set: if bit 0 ("following") is set and the leader
  (AI +0x270) is the user, it clears bit 0, sets the leader to 999 and
  posts 0x805E {7} to the user; otherwise it sets bit 0, makes the user
  the leader and posts 0x805E {6}; either way +0x4C = 3.0. The player
  stores the 0x805E word (player -0xC4); 6 and 7 are Dredd's speech
  categories "orderfollow" (20050..) and "orderstay" (20053..). SP_00's
  Tek Judge Bellis (100017) starts with 14 under a 3, and list 74 drops
  the 3: then "Press action to follow". Ours: the toggle and Dredd's line
  as traced; a following NPC walks after the player while farther than 3
  units (inferred from +0x4C; the order's update is not in the export),
  along the level's NAV1 graph (docs/FORMATS.md, Navigation): it heads
  for the next node on the way to the player's node, and where that node
  is lower it steps off a ledge onto the floor below (ours: the user saw
  the original's Bellis get down from the platform; whether by a path or a
  jump is not traced). The log says where a follower is held up, every 2 s.
* Our pickup prompt still comes from nearness (the original's needs both
  slots full; its radius at 0x61572C is 1.25, report ec6f61cc).
* SP_00 opens its doors with trigger volumes too: entering volume 100151
  sends list 45 (open door 100011), leaving it list 46 (close), and so on
  for 100154/100153, 100156/100155, 100162/100161, 100171/100170,
  100177/100176. The first NPC's line (list 4, 0x8009 to 100184) comes
  from timer 100249, which list 18 enables when the player enters volume
  100052.
