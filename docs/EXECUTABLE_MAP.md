# Map of the original executable

This is a map of the original game's executable, built from the Ghidra
export, so the work can follow one area at a time. It is written in our own
words. No code is copied from the export, and the engine never reads the
executable while it runs.

Addresses are virtual addresses in the original `DreddVsDeath.exe` (image
base 0x400000). The counts leave out exception-unwind stubs and thunks.
Where an area's job is not known yet, it says "unknown". The names are ours.

| Range | Area | Functions |
|---|---|---|
| 401000–41C000 | Core: resource containers, maths, level visibility (pass 0x41A8F0, visible test 0x419E50, box test 0x41BA50), the material table (0x404xxx; each MTRL chunk replaces it, 0x404590) and texture table (each TEXT replaces it, 0x4067C0), collision and body physics (0x40E110, 0x40F870, 0x40FD70) | 420 |
| 41C000–427000 | Particles and weather (named templates 0x420C30, system build 0x421660, per frame 0x421890, colour 0x4223B0; docs/EFFECTS.md; rain drops); the view's sphere test 0x41D180; the beam pool (make 0x41D6B0, per frame 0x41DE10, find 0x41DC90, free 0x41DD60) | 220 |
| 427000–433000 | Sound: level ambience emitters (PHON records, 0x427440–0x4278E0; per-frame pass 0x427480), the voice pool (0x428xxx: volume 0x428970, pitch 0x428A50, distances 0x428AD0, gain by distance and box 0x428C90/0x4280A0, occlusion 0x428B80, play 0x429720); the rest unknown | 252 |
| 433000–43F000 | Level chunk loaders: a dispatcher at 0x438260; MLIN 0x4390D0, SKYB 0x43A190, TXFL 0x43A4B0, MTRL 0x438F90, ENTI 0x435F90, STPS 0x43A290, LITE 0x437DB0. Model lights: built from LITE (0x43B5D0), chosen per model (0x43C120, 0x43B880), dynamic ones added by effects (0x43C2F0) | 219 |
| 43F000–459000 | Multiplayer administration and more; mostly unknown | 643 |
| 459000–45C000 | Console: commands, variables, remote commands | 55 |
| 45C000–462000 | Unknown | 164 |
| 462000–466000 | Cutscenes | 68 |
| 466000–46D800 | Cutscenes: event factory 0x467A70 (types 0-9), events (0x4674E0 type 4, 0x467590 types 6/7, 0x4679D0/0x4675F0 type 9); called from the front end and the save code | 238 |
| 46D800–46DF00 | Entity loading | — |
| 46DF00–46EA00 | Platform: timer, message pump, keyboard, window creation | — |
| 46EA00–47A600 | Direct3D 8 renderer: the level pass 0x474E00 (back faces culled: cull mode set by 0x4799A0), fog texture, shaders, screenshots (0x479E00) | 149 |
| 47A600–47D300 | Sound (DirectSound, WAV) | 101 |
| 47D300–47E100 | DirectInput | 26 |
| 47E100–480200 | Network | 48 |
| 480200–480600 | File input (memory-mapped) | — |
| 480600–484400 | Render resources: beams drawn by 0x4812D0/0x480720 (texture specialfx\\beams.bmp, 0x480660); the Env level mesh loader (0x4839A0), meshes (skinned 0x483800, rigid 0x483BF0, multi-part 0x483D80); a multi-part model drawn bone by bone (0x483570: part i at bone i, 0x4726D0) | 56 |
| 484400–489600 | Saves, checkpoints, network and sentence statistics | 86 |
| 489600–4A0000 | Front end: the menu backdrop's setup (0x4908D1) and camera cycle (0x490E87; trigger by name 0x490DE0; docs/CUTSCENES.md) | 265 |
| 4A0000–4DE900 | Game objects: weapons, pickups, character types, the player (0x4AD5A0, 0x4AE5E0, 0x4C4C90, 0x4C7440) | 898 |
| 4DE900–4EA000 | HUD (docs/HUD.md) | 93 |
| 4EA000–4F6000 | Unknown | 181 |
| 4F6000–514700 | Effects and weapons: decals, cape, litter, muzzle flashes | 411 |
| 514700–51F000 | Speech text (tannoy, scripted lines): the per-level preloads 0x515890 (tannoy, speech 22000 + n) and 0x518210 (scripted, 24000 + n) | 52 |
| 51F000–550000 | AI: behaviours, fuzzy sets | 791 |
| 550000–562000 | Game modes, multiplayer rules, votes, console command list | 367 |
| 562000–56DE00 | Application: start-up, configuration, save files (`*.dsg`), video playback, character list | 242 |
| 56DE00–575A00 | Third-party online matchmaking SDK | 120 |
| 575A00– | Other third-party code: imports, D3DX texture compression and shader assembler, libpng, zlib, the C runtime | 1370 |

## World space

The original's world is **y-down**. Three findings agree:

- The ground test counts a contact as floor when the contact normal's y is
  below −0.458, and as flat floor below −0.707.
- A jump subtracts 5 from the body's y velocity.
- The skeletons stand upright in the model viewer only when y points down.

The engine is y-up. Only y changes sign on load: (x, y, z) becomes
(x, −y, z). That is a mirror. We first turned the data 180° about x
((x, −y, −z)), which kept handedness, but playing both games side by side
showed every level left-right reversed: in SP_00 the original's first turn
is to the right, ours went left. So the original's data and its screen
differ in handedness, and the mirror matches what the original shows. A
yaw from the data is unchanged, and a rotation (x, y, z, w) becomes
(−x, y, −z, w). All of this lives in `src/game/WorldSpace.hpp`.

## Player movement

This is what the player code does, in order:

1. **Commands.** The input becomes a command word and two stick axes. Bit
   0x10 asks for a jump. Bit 0x40 toggles crouch, which swaps the collision
   body. 0x80, 0x200, 0x400, 0x4 and 0x4000 start other actions (weapon and
   interaction states; not mapped yet).
2. **Walk speed.** The forward axis times one speed when it is above zero
   (forward). The same axis times another speed when it is below zero
   (backward). The side axis uses the backward speed. Both are scaled down
   when certain body flags are set (possibly crouching), and capped by a
   limit that a heavy landing lowers for a moment.
3. **Acceleration.** The current walk velocity moves towards the wanted one
   by at most a fixed acceleration times the frame time, on each axis.
4. **Jump.** A jump only happens when the body touches ground (body flag 2
   or 4) and the jump timer has run out. It adds 5 units/s upwards and sets
   the timer to one second.
5. **Physics step.** Gravity times the frame time is added to the y
   velocity, unless the body's "no gravity" flag (0x20) is set. The
   displacement is (walk velocity + physics velocity) × frame time. Every
   step scales by the frame time, so this part of the original does not
   look frame-rate dependent. The jump bug may come from somewhere else,
   such as how input is sampled or the timer. Our engine avoids it either
   way by stepping at a fixed rate.
6. **Mover.** The body slides along what it hits, up to 10 times per step.
   Contacts closer than 0.1 are pushed out. A short probe down (0.02)
   keeps the body on the ground.

The walk and run speeds and the acceleration are globals whose values are
not in the export; `asura_tool report` prints them in the section "player
movement globals, by name". The round 29 report read forward 8
(0x5EFF20), back and sideways 4 (0x5EFF24), acceleration 64 (0x5EFF2C)
and a 0.25 speed scale for body flags 2, 4 or 8 (0x5E494C). The gravity
global (0x61FF58) is set to 10.0 at startup. `src/game/Character.hpp` uses
these values.
The jump of 5, the one-second jump timer and the ground limit of 0.458
come from the code itself.

## Weapons

The first-person weapon code (`FUN_004e77c0`, Ghidra line ~172570) switches
on a weapon number and loads that gun's HUD model by name, then asks the
model for its "muzzle" bone:

| Number | Gun | HUD model | PCChars file |
|---|---|---|---|
| 3 | nothing in hand (fists): no gun model (`FUN_004f0950` returns 3 for an empty slot) | | |
| 4..9 | Lawgiver with one of its six ammunition types: HUD_Lawgiver plus HUD_Lawgiver_bits, attached at "attachments" and turned to frame (n - 4) of HUD_Lawgiver_bits_cycle | HUD_Lawgiver | Lawgiver |
| 10 | perps' pistol | HUD_Perp_Pistol | PerpPistol |
| 11 | Judge shotgun ("Judge Pump", "Arbitrator") | HUD_JudgeShotgun | JudgeShotgun |
| 12, 13 | Law Rod (two fire modes) | HUD_LawRod | LawRod |
| 14 | Spit Gun | HUD_SpitGun | SpitGun |
| 15 | Las Rifle | HUD_LasRifle | LasRifle |
| 16 | Stump Gun | HUD_StumpGun | StumpGun |
| 17 | grenade launcher | HUD_Grenade_Launcher | GrenadeLauncher |
| 22 | Las Pistol | HUD_LasPistol | LasPistol |

The arms' animations are named per gun (`HUD_RDreddArm_JudgeShotgun_Reload_2`,
`HUD_LDreddArm_StumpGun_Reload2`, ...) and looked up through a table the
code fetches by the name "HUD" (`FUN_004e0a10` gun, `FUN_004e0aa0` left arm,
`FUN_004e0b30` right arm; layers RIGHT ARM 0, LEFT ARM 1, WEAPON 2 by the
name list at 0x613E50; rows are actions from `FUN_004eecd0`, 7 = melee;
docs/HUD.md section 4). Arresting uses its own HUD model, `HUD_Manacles`,
with `HUD_Manacles_Arrest`. Animation tables are loaded by `FUN_004331a0`:
a stance's number comes from `FUN_0042d560`, which looks the name up in four
lists (0x613D48 stances, 0x613D68 the 46 rows, 0x613E20 the 12 columns,
0x613E50 the HUD's three); cells store the clip name's hash.

The string table names the guns ("Law Giver", "Pistol", "Judge Pump", "Law
Rod", "Las Rifle", "Grenade Launcher", "Spit Gun", "Stump Gun", ids
0x249..0x251, with "None" at 0x24E) and the Lawgiver's ammunition
("Standard", "Ricochet", "Incendiary", "High Ex", "Heat Seeker", "Armour
Piercing", 0x36E..0x369). It also has the rules the player sees:

- "Weapon slot A" / "Weapon slot B": two guns can be carried; the controls
  have Weapon 1, Weapon 2, Prev/Next ammo type, Melee and Drop weapon.
- "Press action to swap weapon" (0x26A) and "Press action to get ammo"
  (0x360): a swap and rounds for a gun already carried wait for the action
  key. A new gun with a slot free is taken on touch: the item-touch handler
  0x4C5010 (which also collects Medi-paks) hands it over; the play-test
  showed the original's SP_00 script expects no key there.
  The 0x26A in `FUN_00535ce0` is an NPC speech id, not this string; the
  prompt comes through index 11 of the use-prompt table (docs/SCRIPTING.md section 8).
- "Grab the Lawgiver in front of the range" (training, 0x260): the Lawgiver
  is a pickup placed in the level, so the player starts without it.
- Medi-paks: "allow you to automatically recharge your health bar to full
  when it reaches zero. You can carry up to three" (0x25E). There is also a
  shield that "slowly recharges itself" (0x25D) and the Lawmeter (0x25F,
  0x264, 0x265: it falls when you kill innocents or perps who surrendered,
  rises with arrests, and at zero the SJS are sent after you).

Not traced yet: each gun's damage, rate of fire, magazine and how much
ammunition a pickup holds (no named values in the export), and which of
4..9 is which ammunition type.

## Entities

The ENTI loader (0x435F90) reads a chunk and hands it to a factory
(0x435C70). Ids 100000–199999 and 200000+ are registered in two different
lists. Types 1, 2, 3, 10, 11, 13, 14, 24 and 28 build engine-level objects
there. Every other type goes to the game's own factory (0x551530), which
builds one class per type. The table gives the object's size in bytes and
what it is, where that is known.

| Type | Size | What |
|---|---|---|
| 3 | 0x24 | named scripted object ("doorstand", "train", "traffic", "Psi_cage_1"): probably what moves doors and vehicles |
| 6 | 0x140 | glass pane: size, a matrix, a corner, a colour, uv ranges and a texture path (docs/FORMATS.md "Glass panes"; layout from the data) |
| 7 | 0x8C | prop: placement, then the rigid mesh's hash (2,441 placed). Built by 0x5511C0 on the base 0x4B79D0; handler 0x4B8E10: 0x8007 kills (health > 0), 2 removes (docs/SCRIPTING.md 7b) |
| 8, 9, 0x11, 0x15, 0x17 | 0xEC, –, 0x154, 0xB4, 0xA8 | placed objects with a model |
| 0x13 | 0xDC | movers (doors, lifts): start, end, speed, six sound ids (FORMATS.md) |
| 0x18 | – | music cue (0x447930, vtable 0x5E5AD0): track, fade, loop; on message 5 it sends itself 0x35 (see Music) |
| 0x8001 | 0x6A4 | character: names its NPC template; its AI (at -0x588 from the handler's `this`) reads its block with 0x549380 and keeps an order stack (docs/SCRIPTING.md 6a) |
| 0x8002, 0x8003 | 0xD0, 0xD4 | grenades (load `stumm_grenade.asr`) |
| 0x8005 | 0x14 | AI spawn group ("Hoods_subway", "Zombies") |
| 0x800E | 0x78 | AI spawner naming a template ("VampireM_SeekPlayer") |
| 0x8012, 0x8013, 0x801D | 0x13C, 0x140, – | one shared class |
| 0x8019 | 0xD0 | man trap (`mantrap`, `mantrap_anim`) |
| 0x8016 | 0xAC | Tannoy (constructor 0x4B8370, reader 0x4B86B0, handler 0x4B8500): message 3 plays line n once (speech 22000 + n, "tannoy" text n) by posting 0x8067 to itself, 4 stops it (0x806C). 263 placed. Shares its base class 0x4B79D0 with type 0x17 (docs/SCRIPTING.md 7a) |
| 0x800B | 0x34 | Objective marker point (record 0x4DD650, reader 0x4DD8D0, live object 0x4DD2E0 vtable 0x5F0F34, drawn by 0x4E7FB0): position, offset, attach, colour, flags (bit 0 visible, bit 2 own colour). docs/OBJECTIVES.md section 5 |
| 0x801A | 0xAC | psi cage (`Psi_Cage_Closed`) |
| 0x801C | 0x44 | Item spawner (factory 0x4DA960, vtable 0x5F0C08, on the placed-object base 0x455740; +0x24 set to 30.0): the item block (0x4520E0) gives the item kind; SP_00's three hand out the weapon table's guns (Lawgiver, shotgun, Law Rod), the deathmatch and arcade levels hold 7..56 each. The neighbouring class 0x4DA180 (`tag_a`, `tag_b.asr`) is the deathmatch flag, not this |
| 0x801F | 0xA4 | arcade spawn list |

A character's constructor looks its model up in the character name table at
0x615738, by the index the NPC template holds. Medpacks (`medpack_small`)
are made by the character code (0x4CC260), probably dropped by characters.

## Music

The music player is `FUN_004271e0(track, loop, fade)`. It opens
`"sounds\music\" + name` (FUN_00426d40) in one of two slots and starts it;
the track that was playing fades out over the fade time, or stops at once
when the fade is 0 (`FUN_00426fe0`). With a sound setting below 2
(`FUN_0047c890`) the fade is always 0.

The names are a table of 42 pointers at 0x5F389C (report 31):
tension\ambient1..4, action\breakbt1..7, tension\concrete, action\dnb1..2,
action\industr1..3, action\lawgiver, action\messiah, action\militar1..2,
tension\muzak1..2, tension\orchstr1, tension\tension1..9, tension\theme1,
tension\ambient5, tension\muzak3..4, tension\ambient6..7,
tension\outtakes, tension\complete, tension\orchstr2. The table says
`.wav`; the PC files are Bink audio, `Sounds/Music/<Tension|Action>/*.bik`.
Track n is entry n - 1: the opener reads `[track * 4 + 0x5F3898]` (its code
bytes in report 32), and the word at 0x5F3898 is not a name, so track 0 is
"no music".

Who plays what:

- Message 0x35 (`FUN_0043c9d0`): f32 fade, u8 track (0 fades out), u8 loop.
  Nothing happens if that track is already playing.
- The credits page (`FUN_0048a940`) plays track 0x1F, looped, fade 0.5.
- In Battle (multiplayer, game type `DAT_00614114` = 1), `FUN_00484ba0`
  starts a level's music when none is playing, from an 11-entry table by
  level number (`DAT_0061410c`): 33, 14, 1, 25, 25, 19, 21, 13, 9, 12, 8
  (theme1, dnb2, ambient1, tension2, tension2, militar1, muzak1,
  dnb1, breakbt5, concrete, breakbt4).
- Loading a save restores the saved track (`FUN_004ab960`).
- Message 0x8035 (`FUN_00562590`) is something else: it carries an int
  from a character, not a track.

**Report 37 and the level script.** The cue's message is f32 fade, then
the track byte, then the loop bit, sent to target 8 (the music player)
with the cue as sender. What fires the cues is the level script
(docs/SCRIPTING.md): e.g. ar_01's timer 100047 (duration 0, enabled)
sends list 0 on the first frame, and list 0 triggers cue 100046.

**Story and arcade music (report 36): the music cue entity, ENTI type
0x18.** The loader's factory builds it at 0x447930 (vtable 0x5E5AD0) on the
base entity 0x446AC0. All entities of that base handle messages in
0x446900: 2 resets, 3 enables, 4 disables, 5 triggers (vtable +0x28, only
while enabled), 10 calls +0x2C. The cue's +0x28 method (0x4479A0, outside
the export) makes message 0x35 of 8 bytes and copies its fields into it,
so the cue plays its track. Its record (32 bytes, 106 in 37 files): id,
type, base version 2, "starts enabled" 1, version 1, track, f32 fade, loop
(ar_01: track 35, fade 0.5, loop 1). The stored messages hold the trigger:
ar_01 list 0 sends message 5 to the cue 100046, and the same holds in
ar_02..ar_04. Which entity or cutscene event sends that list, and when, is
the next step: list senders include the trigger base class 0x4482F0
(u16 list ids for its events), cutscene events (0x4674E0 sends one with
sender 999) and characters (0x4D0CD0). The report lists every cue and the
messages aimed at it, and prints the bytes after the 0x35 call to confirm
which word is the track and which the loop.

The older notes below came before the cue was found.

Where story and arcade levels send 0x35 is still open. None of the 5,160
stored messages (SMSG, report 32) is a 0x35. Stored message lists are sent
by `FUN_00443cd0(listId, sender)`: list ids are one number space split
over the level's two SMSG chunks by ranges at 0x5E577C, and entities keep
u16 list ids (0xFFFF = none) that they send on their events. The other
message paths (`FUN_0043f700`, `FUN_0043f8d0`, `FUN_0043d590`) replay
bundled or recorded messages (network, message 0x13 and 0x14). The report
now scans every non-geometry chunk for a 0x35 record and groups the
cutscene events (CTEV) by type.

## Animation tables

Clips are not picked by name in code: the code asks for a table by name
(`FUN_0042d830("HUD")`, `FUN_004e0a10`) and reads the clip from it. The
tables are the ATBL chunks (FORMATS.md): one per animation set and stance,
rows of movement (stand, walk, walkback, run, runback, sprint, runleft, ...)
and columns of clips layered on it (Fettle, throwgrenade, fidget,
shot_torso, melee, onfire). Which row and column the code asks for in each
state is not traced; the report lists every table's rows and columns.

## Start-up: movies and the profile page

- `FUN_004905a0` (update of the splash page, global `DAT_00671b74`) steps
  through three 16-byte entries at 0x5ECBF0 (name, width, height, movie
  flag): "vug", "sierra", "rebel", all movies. `FUN_00565ff0` plays
  `FMVs//<name>.bik` with RAD's library and returns 1 when the file will not
  open, 2 when a key ended it, else 0. The page compares the result with 3
  to skip the rest, which never matches, so a key ends one movie only.
- After the third entry, `FUN_00492820` loads the front end's levels and
  skins and shows the title (state 0x71).
- `FUN_00491ed0`, state 0x71: any key opens the profile page (slot 0x12, Quit
  in place of Back) when no profile is loaded (`DAT_0061415c == 0`), else the
  main menu. The PC path loads none before this: `FUN_004846e0`, which sets
  it, is called from the profile page (`FUN_004941f0`, `FUN_00489c70`) and
  from `FUN_00569670`, reached only from `FUN_00564f40` when `DAT_00614122`
  is set.
- Music: `FUN_004271e0` (play) is called only from the 0x35 message
  handler, the credits page, Battle's level table and a versioned state loader
  (`FUN_004ab960`, likely save games: it restores the track and its loop
  flag). No front-end
  page other than the credits starts music.
- Menu music, searched again: nothing in the executable builds a message
  0x35. Messages are made by `FUN_0043f630(type, size, ...)`, and no call
  passes 0x35; the calls that take the type from data are the stored lists
  (`FUN_004439e0`, from SMSG), the replay/network paths (`FUN_0043cf00`,
  `FUN_0043f830` via `FUN_0047db10`, `FUN_0043f8d0`) and two that pick 3 or
  4. Records at 0x35 in other code (`FUN_00529b70` "BackAway", the type list
  in `FUN_00545990`) are AI states, not messages. So the menu's music, if
  the PC game plays one, has to come from data: `envs\sp_menu.pc`
  (the name returned by `FUN_00566f90`) or
  `graphics\frontend\menus.asr` / `levels.asr` / `skins.asr`. The report's
  "menu music" section dumps those files.
- Report 34 (the user's data) answers it: none of those files holds music.
  `SP_Menu.pc` has 269 chunks (cutscenes, characters, sounds, one stored
  message list with a single 0x3 message); its strings name only character
  and weapon sounds. The front-end `.asr` files hold textures only (RSCF,
  RSFL, TTXT). No string in any container names music, a theme, a `.bik` or
  "tension". No chunk holds a 0x35 record. Stored message types are read as
  stored (`FUN_00436050`: u16 type, u16 size, u32 target, payload padded to
  4) with no translation, and the data uses only 0x2-0x10 and 0x8001-0x8014.
  Cutscene events (`FUN_00467a70` builds types 0-9, `FUN_00563240` the
  game's 1000-1002) have no path to the music player either.
- So in the PC build music starts only from: message 0x35 (which on PC can
  only arrive through the replay/network paths), the credits page, Battle's
  level table (`DAT_00614114 == 1`) and loading a saved game. As far as the
  executable and the data show, the PC front end and the story levels start
  no music. The user confirmed the original does play music in the main
  menu and in story levels, so a path is missing from the export: most
  likely a call inside code Ghidra never made into a function (the menus'
  item callbacks are `LAB_` addresses, FRONTEND.md). The report now reads
  the machine code itself ("music calls in the machine code", in the
  executable section): every direct call to 0x4271E0 (play), 0x426FE0
  (fade out) and 0x426D40 (open track), every word holding one of those
  addresses, and every call to 0x43F630 with 0x35 or 0x8035 pushed before
  it, each with the bytes before the call (the pushed track, loop and
  fade). Calls outside the functions above are the missing path.
- Report 35 found it: 24 direct calls, no pointer words. Besides the known
  callers, two play calls sit in code the export does not hold:
  - 0x490FF6, in a page method after `FUN_00490de0`: if the page's state
    (+0x20) is 0 (active) or 2 (opening) and `FUN_00426cb0()` (the track
    playing) is 0, play **track 24, `tension\orchstr1`, looped, fade 0.5**,
    then go on to the base class method. This is the menu music: the user
    hears it as soon as the start screen follows the movies.
  - 0x48C9EF, in the class of screen 0x15 (level results, constructor
    `FUN_0048c950`): plays **track 41, `tension\complete`**; its loop and
    fade are pushed further back than the 32 bytes shown (the report now
    shows 64).
  - Starting a game (`FUN_00491880`, front-end actions 100, 0x6B, 0x6C,
    0x6D) fades the music out over `DAT_00613eb0`; `FUN_0049e170` stores
    0.75 there, and the report now prints its starting value. Ending a level
    (`FUN_00484850`) stops it at once (fade 0).
  - A 0x35 message (size 8) is built at 0x4479A0, also outside the export,
    in a method that copies its payload from the object (`this+0x18`):
    a likely source of the story levels' music. The report now shows the
    code each call sits in and the words (vtable slots) that point to it,
    to name the classes.
  The earlier search missed the start-game fade-outs because it cut its
  list short; they are in the export (FUN_00491880 lines).

## Objectives

`objs` loader 0x552590, node list 0x55EB20, factory 0x55DE70, shared readers
0x55F890 / 0x55F600 / 0x55F280, update 0x55DAA0, evaluate 0x5612F0 and
0x561AB0, outcome 0x561280, HUD texts 0x55E4A0, own marker 0x560F90. The
message handler (vtable 0x5EFF34 slot 1) and most per-kind methods are not in
the export. Everything is in docs/OBJECTIVES.md.

## Round 62 additions

| Address | What |
|---|---|
| 0x4E3000 | HUD: the use target's corners. Projects the target's box (+0x84, min/max turned by its orientation) and draws the four corners at its screen bounds; without a box, (-0.25, -0.25, 0.25, 0.25) from 0x615CE8 over the distance (docs/HUD.md 3.7b) |
| 0x4E1A80 | HUD: one corner, two filled bars in hudcolour: 30 x 6 and 6 x 24 in width/1280 units (0x5EE418, 0x5EE49C, 0x5F173C) |
| 0x418930 | Text in a rect: line height = font +4 x scale (0x5E8464 = 1); wrapped lines advance param_5 times it (0.8 for the HUD's queues); only lines that reach into the rect are drawn |
| 0x468330 | Cutscene letterbox: black bars top and bottom, e = b / (2b + 1) of the height each, b = (C / A - 1) / 2, A = 0x613D14 (screen aspect), C = 0x613E9C (cinematic aspect, value not in the export) |
| 0x4682B0 | Cutscene FOV correction for the letterbox: 1 / (1 - 2e) |
| 0x4682F0 | True while a camera cutscene with the letterbox flag (4) is playing |
| 0x487800 (part) | Level frame: with a camera cutscene playing (0x6214D0), a key (0x408340) skips every playing cutscene (vtable +0x10) unless one has played less than 2 s (0x5EA00C); in multiplayer it sends 0x8074 instead |
| 0x565170 | The level lists by game mode (0x614114): 0 story, 13 from 0x6178D8 (sp_00..sp_11, epilogue); 1, 11 from 0x61790C (basement, dm_*); 2, 12 from 0x617938 (ar_01..ar_12). 0x5651D0 gives entry 0x61410C, 0x565210 finds a name's index |
| 0x565270 | envs\sp_02end.pc after story level 2 when 0x6147C4 is set |
| 0x4E22A0 | HUD queue A for chat and named lines: "%ls: %ls" (speaker) or "%ls <%ls>: %ls" (0x8070, team), drawn at 0.75 (0x5F7098); duration max((len + 1) x 0.1, 7) |


## Round 63 additions

| Address | What |
|---|---|
| 0x4B1C50 / 0x4B1730 | ENTI 0x8007 moving target (0xAC bytes): factory and constructor on the placed-object base (docs/SCRIPTING.md 7c) |
| 0x4B1D20 | Target update: mode 1 to the current point then still, mode 2 round the points; per point x, y, z, speed |
| 0x4B1CD0 | Target death: event-3 lists (0x451910), health 0, swap to the FRAG replacement (0x4511C0) or remove (0x440CC0) |
| 0x4B1FF0 | Target save writer: version, mode, point, last point, count, a word, five words, the points |
| 0x46A4D0 | SHAP's registered record (table 0x642F28, up to 300; 0x46A3A0 finds one by mesh hash): flags bit 1 a 0x3C part, bit 2 a 0x10C part, bit 4 the FRAG key at +0xC |
| 0x4369B0 | FRAG reader: key, count, 24-byte entries; kept by key in 0x633330 (0x41F670 finds, 0x41F700 adds) |
| 0x41F9A0 | A FRAG set's replacement model: the first entry with flag 2 |
| 0x41F9E0 | Throws a FRAG set's pieces: each non-replacement entry, `pieces` copies, from its offset (flag 1) or a random point in the SHAP bounds, pushed outwards with a random part (0x4A5F20 makes each piece, 0x10C bytes) |
| 0x41FEF0 | Breaks an object's mesh at a scale: finds its SHAP record and FRAG set, calls 0x41F9E0 |
| 0x4B15B0 / 0x4B1650 | The engine's 0x8007 (object destroyed) builds a 0x108-byte breaker that calls 0x41FEF0 at scale 1 |
| 0x4B3BF0 | Another breaker: scale 4 for one object kind (0x1A051C00), else 1 and an effect (0x4FD470) |
| 0x551530 | Game entity factory: 0x8007 is case 6 of the 0x8001 range (0x4B1C50) |

## Round 66 additions

| Address | What |
|---|---|
| 0x4C5010 | The player's item-touch handler: by item kind, rounds for a carried gun, the gun into a free slot, Medi-paks counted |
| 0x4AE5E0 | Reads the weapon keys: slot 5 calls 0x4F0660 (prev ammo), slot 6 0x4F0600 (next), slots 8, 9 the weapon slots |
| 0x4F0600 / 0x4F0660 | Set the gun manager's next (+0x61) / previous (+0x62) ammo request |
| 0x4F6390 | The Lawgiver turns its ammo type: (type + step + 6) mod 6, id 4 + type, four per-type words |
| 0x4F6B40 | The Lawgiver's update: a pending request turns the type (+1 for next, -1 for previous) and enters state 4 |
| 0x4EAAA0 | A weapon's stats by id (4..9 the Lawgiver's types from per-id tables) |

## Round 67 additions

| Address | What |
|---|---|
| 0x4F68A0 | A Lawgiver shot: takes the type's rounds (0x5F293C), fewer left means reload; type 0 also charges the shot timer by 0x5F2924 |
| 0x55B1A0 | A character's draw: a model whose name holds "ethereal" (the test at 0x55B875) goes to 0x56A220 instead of the normal pass 0x483150 |
| 0x56A220 / 0x569D90 | The ethereal draw: bone matrices, then per shader pass the mesh with blend mode 7 (zero, one: depth only), then mode 5 (source alpha, one) |
| 0x478940 | Blend modes by number: the source and destination factors it sets (render states 0x13, 0x14) and blending on (0x1B) for modes 1..9 |
