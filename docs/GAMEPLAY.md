# Gameplay

What happens in a level once it is loaded, and where each part comes from.
Two kinds of sources are kept apart here: **the game's data** (read from
your own copy, so it is the original's) and **ours** (a first version
written for this engine, to be replaced by the original's rules as they
are traced in the executable). The code is in `src/game/Actors.*` (the
rules, no SDL, unit tested), `src/game/Character.*` (movement) and
`src/engine/LevelPlay.cpp` (drawing and input).

## Characters

From the data:

- Every character entity (ENTI type 0x8001) names an NPC template, such as
  `HoloHoodF_Pistol_Loiter`. Its placement block gives where it stands and
  which way it faces.
- The template (`Misc/NPCTemps.asr`, see FORMATS.md) gives a character
  index. The executable's table of names turns that into a model, and the
  model is `PCChars/<name>.asr`: a skinned mesh with its texture.
The holograms' models (`ethereal_hood_male`, `ethereal_hood_female`) are
drawn as the original draws every model whose name holds "ethereal"
(0x55B875, 0x569D90): a depth-only pass, then added to what is behind by
the texture's alpha (blend mode 5), so only their nearest surface glows
and the room shows through. Their lighting in that pass (a vertex shader)
is not traced; ours uses the usual vertex light.
The test reads the model's own name (the model at +0x28 of the drawn
object), and a global flag byte (0x6847C0, copied from the cheat settings)
can turn it on for every model. SP_00's hostage, Hostage_CasualFemale, uses
model 20, `casual_female`, by the template table and her placement, so the
test does not pick her (unless that flag does).

How we use it:

- The model is turned to the entity's facing and stands on its placement.
- **Animation.** The model's skeleton (an HSKN in the same file with a bone
  for every index the vertices use) and the HCAN clips with one track per
  bone pose it. Each vertex is moved by up to four bones from their bind
  pose to the animated pose and blended by weight (src/game/Skinning).
  Characters within 40 units are skinned every frame; farther ones keep
  the rigid model. The clips come from the animation tables as the data
  links them: the model file's slave table names its master set, and each
  cell is the slave's clip or the master's (FORMATS.md). Unarmed
  characters use HANDS EMPTY, armed ones ONE HANDED WEAPON NEUTRAL. The
  row for each state is found by name in the table: stand, walk, death
  (else crumple; held on its last frame), surrender_fidget. Which cells the
  original reads in each state is not traced (ours). Without a table the
  clips are found by name; without a skeleton the rigid model tips over
  when it dies. The lookup lives in src/game/ActorClips and the report
  tool runs the same code ("character animation" section): per model, the
  skeleton chosen, the clips found, clips the tables named but that did not
  fit (and why), and how far each clip moves the mesh. Characters did not
  animate in play: report 34 showed every model drawn rigid, because the
  meshes store bone values as 3 x the bone number (FORMATS.md, Meshes) and
  no skeleton had enough bones for the raw values. The decoder now divides
  by 3.
- Who is hostile is read from the template name (ours): hoods, punks,
  suits, cyber goths, inmates, cultists, graffiti artists and sentry guns
  are perps. Vampires, the undead, zombies and skeletons are undead. Judges
  are on your side. Hostages, civilians and robots are neutral. A
  character holds a weapon unless the name says `Unarmed` (or `SprayCan`).
- Health is the template's float at +0x28 when it looks like one (30 in
  the civilians sampled), else 100. Not confirmed.

## Player

- **Movement** follows the original's model, described in
  EXECUTABLE_MAP.md under "Player movement". Forward has one speed;
  backwards and sideways share a lower one. The walk velocity moves towards
  the wanted one by at most a fixed acceleration. Crouch swaps to a shorter
  body, slows you down, and stays on while something is overhead.
- The jump (5 units/s, one second between jumps), the slope limit and the
  movement values come from the original: forward 8 units/s, back and
  sideways 4, acceleration 64 units/s², gravity 10. Crouching scales the
  speeds by 0.25, the original's value for some body flags (which flag is
  the crouch is not confirmed). The crouch body sizes are ours.

## What the player carries

As in the original (EXECUTABLE_MAP.md, "Weapons"):

- The player starts every level with no gun and no ammunition: fists, the
  challenge, the jump and the action key.
- Two guns can be carried, in weapon slots A and B; Weapon 1 and Weapon 2
  switch between them, Drop weapon puts the one in hand on the floor.
- Guns are picked up with the action key. Near one the game's own prompts
  show: "Press action to swap weapon" (a new gun: into an empty slot, else it
  replaces the one in hand, which is left on the floor) and "Press action to
  get ammo" (a gun you already carry: its rounds are added).
- The guns and their HUD models are the original's (game/Weapons.hpp), and
  the HUD names them as the game does ("LAW GIVER", "JUDGE PUMP").

Punches reach 2.5 units straight ahead, as the original's player (NPCs
1.75, bots 2.0; 0x4EFD30, 0x4F58D0), and show no text: the original has
none. Nor do the challenge, arrests, pickups or weapon switching: our
texts for them are gone. Still ours until traced: the punch's damage (15) and rate (twice a
second, from Melee, or from Fire with no gun), every gun firing like the Lawgiver,
a 25-round magazine, perps dropping their gun with 12 rounds when stopped,
and dropped guns drawn as a small turning gold box. The level's own pickups
(probably ENTI 0x8016) are not placed yet: the next report lists them.

## Rules (ours, for now)

| What | Value |
|---|---|
| Fists | 15 damage within 1.5 units, twice a second |
| Guns | 25 rounds a magazine, 12 in a dropped gun, 4 shots a second, 34 damage, 1.5 s reload |
| Perps | notice you within 30 units with a clear line of sight; turn, wait 0.6 s, then fire about every 1.2 s for 6 damage; accuracy falls off past 10 units |
| Undead and unarmed perps | walk up and hit for 10 within 1.6 units, once a second |
| Moving in | 2.2 units/s, stopping at walls and ledges |
| Challenge (E) | armed perps in sight within 15 units give up half the time; unarmed ones always do |
| Arrest (action key) | the nearest perp who has given up, within 2.5 units |
| Death | Jump, Fire or the action key returns you to the start with full health |

The HUD shows health (bottom left), ammo (bottom right), the perps still
standing, arrests and kills (top left), civilians hurt, a red flash when
you are hit and a crosshair. Shooting a civilian or a judge counts against
you; the original's sentencing score is not traced yet.

## Objects

- **Props** (ENTI type 7) name a rigid mesh by its hash (FORMATS.md). They
  are drawn and are solid, like the level.
- **Doors and lifts** (ENTI 0x13) are drawn from the model hash in their
  40-byte tail. Each moves from its start to its end position at its own
  speed and plays its start and stop sounds (FORMATS.md). Report 31: all
  224 door meshes are stored about their own origin, and most doors slide
  up by about 2.2 units. They open while the player is within 3 units
  (ours): what opens them in the original is not traced. The CTTR, CTAC,
  CTEV and CTAT chunks belong to the cutscenes, not to doors.
- **Other placed objects** with a model hash are drawn.
- **The Lawgiver in your hand** is the multi-part mesh whose name holds
  "HUD" and "Lawgiver", with its file's TEXT and MTRL. Its parts are stored
  each about its own bone: the original builds a model instance, finds the
  "muzzle" bone and plays HUD_Lawgiver_* animations on it. Until we pose it
  on its skeleton it is shrunk into a small box low on the right of the
  view, so it cannot cover the screen. F7 hides or shows it. The report
  section "hud weapon" lists its parts and skeleton chunks for that work.

## Not done yet

- Character animation (the HCAN clips play in the browser's Animations tab
  but not on characters in the level).
- Pickups (medpacks, ammo), grenades, the other weapons and ammo types.
- Sounds for shots and hits.
- Objectives, the sentencing score and the end of a level.
- AI spawners (ENTI 0x8005, 0x800E, 0x801F) and the original's behaviours
  (Loiter, Patrol, SeekPlayer and the rest, in the AI area 51F000–550000).

## Music

Music is played by track number (game/Music, engine/MusicPlayer), as the
original does: the new track starts at full volume while the old one fades
out over the fade time (linear here: ours). Tracks stream from the Bink
files a second ahead and loop when asked. The volume is the profile's music
volume. The credits page plays track 0x1F as the original does. Levels
start their music through message 0x35, but where that message comes from
is not found yet, so story and arcade levels are silent for now. (Battle
levels pick from a table by level number; Battle is not built yet.) In the asset browser, J in
the Levels tab steps through the 42 tracks.

## Characters with a multi-part model

Most PCChars files hold one skinned mesh; Serving_Bot.asr (SP_00's serving
droid, 100164) holds a multi-part model instead, whose parts each follow
one bone of its 38-bone skeleton. The game view poses such a character
part by part, as the original draws multi-part models (0x4726D0), and
plays its clips (Serving_Bot_Stand, _Walk, ...) as for any other.

Challenging (ours, until the original's rules are traced): perps and
civilians other than hostages answer it; unarmed ones always give up.
SP_00's arrest training needs the droid, a civilian by its template, to
give up and be arrested.

Once challenged a character plays its move into surrender once (row 21
"_surrender", the droid's "_Surrender"), then holds the loop (row 23
"_surrender_fidget", the droid's "_Surrendered"). Once arrested it plays
"_arrest" once (row 35), "_arrested" once (row 36), then the loop
"_arrest_fidget" (row 37); the droid plays "_Arrest" and then holds its
"_Arrested" pose (a 0 s clip). Each step's length is its clip's duration,
counted from the state change (ours: the row order and names give the
sequence; the original's state machine is not traced). Until this round
the loops were played straight away, so the droid snapped from standing to
arrested. Arrested characters stay where they are. Dredd's arms play the
HUD table's arrest row (action 8, HUD_LDreddArm_Arrest /
HUD_RDreddArm_Arrest) on an arrest. While a character says a line it plays
its "_talk" clip (the droid's "_Chat"); which clip the original plays for
speech is not traced (ours). It keeps its feet where they are and turns
its upper body towards Dredd, up to 1.4 radians, shared between the
spine, neck and head bones (game::turnUpperBody; ours, from the user's
comparison: the original's look-at code is not in the export). An NPC on
a route turns towards each point at the turning rate instead of at once
(ours).

### Challenge and arrest shouts, and the rap sheet

From the Ghidra export (in our words):

* Speech by category. A character's speech id is
  10000 + voice x 29 + offset[category] (FUN_0051E150), with voice from a
  table by speaker type (0x5F3CF8, i32; FUN_0051D210 lists the types
  that have one) and offset from a table by category (0x5F3E30, i8).
  FUN_0051EB90 queues a request (category < 0x12, speaker) in the speech
  queue (0x681D30, 0x18 bytes a slot).
* Challenge. The Challenge key (slot 19, Ghidra line ~135886) queues
  category 0 for the player's speaker, once its previous request is done
  and a timer has run out: Dredd's "challenge" line.
* Arrest (message 0x803D to the player, line ~135107): the message
  carries the perp's charges as (crime, count) byte pairs. Each is added
  to the player's rap sheet (FUN_005624B0); the sentence is the sum of
  months[crime] x count over the crime table (0x6174A0, 50 records of
  0x14 bytes: text id, months, ...). The sentence is rounded up to 1, 3,
  6, 12, 24, 60, 120, 180, 240 or 1200 months (FUN_005621D0; 0 stays 0)
  and that picks the speech category 8, 9, 10, 11, 12, 13, 14, 15, 16
  (others 17) (FUN_00562250): Dredd's arrest line names the sentence.
  The rap sheet shows for 2.5 s (hud+0x14C).
* A perp's charges (FUN_00562750, by the character's class at +0x28):
  classes 1-5 and 0x20 have none; 7-0xB and 0x10-0x14 get one or two
  crimes of at most 120 months; others one of at most 6 months. A crime is
  drawn at random among the table's records up to that sentence
  (FUN_005623C0; the table is in rising sentence order). Some events add
  charges in play (0x1B, 0x31).
* The rap sheet (FUN_004E0FF0): labels right-aligned at x 0.37 (flags
  0x18), values left at x 0.39 (0x10). "Name :" (string 48) at y 0.25 with
  "surname, first name" or "surname, first name 'nickname'" from the
  names table (n_En.asr "names": surname 0..98, first name 100..198 for
  one gender and 200..298 for the other, a nickname 300..387 one time in
  three; FUN_004E0F70); string 0x1A0 for class 0x21. "Charges :" (49)
  at y 0.29, then each charge's text wrapped in (0.39..0.79). "Sentence :"
  (50), then "Life" (65) for 1200 months, else the number with "Month"
  (63) / "Months" (64) below a year, "Year" (61) / "Years" (62) above.

Report 97600675 printed the tables:

* Voices by speaker type (0x5F3CF8): 46 voices (0..45) over types 1..69;
  type 0 has none (-1), nor do 2, 39, 45, 50 and 54..56. Category
  offsets (0x5F3E30): 0, 4, 5, 6, 8, 10, 11, 12, 14, 16, 18, 19, 20, 22,
  24, 25, 26, 27, 28 for categories 0..18, so a category owns the slots up
  to the next one's offset (category 0 four, category 3 two, ...); the
  slot used is offset + a shuffled pick among them (0x680698, refilled by
  FUN_0051E380; FUN_00514A80). 0x5F3E48 marks categories 8, 9, 16, 17.
* These are the AI characters' voices (street_judge_male, psi judges,
  perps, ...): no judge_dredd file is among ids 10000..12999, so Dredd's
  shouts are found some other way (his speaker type, player +0x78, has
  no voice in this table). The report now lists every speech id and file
  under Dredd's speech folders to find them.
* The crime table (in rising months, as FUN_005623C0 needs): 49 crimes
  plus the empty record 0, from 1 month (goldfish or hamster without a
  licence, parking) to 1200 (murder of a judge, record 49). The third
  word of each record is 2, 5, 8, 10, 15, 20, 25 or 30: not read by the
  functions traced so far.

Dredd's own lines (report 48903e86, Ghidra FUN_00515850 and FUN_0051E380):
his speech ids are 20000 + an offset per category + a shuffled variant, 18
categories. The executable sets each category's shuffle size (23, 16, 1,
4, 2, 4, 3, 2, 3, 3, 2, 2, 3, 3, 3, 2, 3, 5) and the files of his speech
folders fall in exactly those runs: 20000.. challenge (23), 20023.. taunts
(16), 20039 stummgas, 20040.. ammo, 20044.. weapon, 20046.. health
requests, 20050.. follow, 20053.. stay orders, then the sentences 20055..
(1 month) to 20079.. (life, 5). So the offsets are 0, 23, 39, 40, 44, 46,
50, 53, 55, 58, 61, 63, 65, 68, 71, 74, 76, 79 (game/RapSheet). Each
category keeps the variant to say next and the one after, never the same
twice running (the set-up is traced; moving on after a line is ours).

In the game now (game/RapSheet, engine/Speech.cpp):

* E (Challenge) says Dredd's challenge line unless his previous line is
  still playing.
* Every perp gets its charges when it is placed (FUN_00562750) by its NPC
  template's word at +24, taken to be the class that function reads
  (inferred: the template list prints SJS judges as 0x20, which has no
  charges, and punks as 10, which get up to two crimes of 10 years or
  less). The serving droid is class 26: one crime of at most 6 months.
  The original's tutorial droid showed arson (15 years), which these rules
  cannot give: its charge is in its own record (docs/FORMATS.md,
  character tail: crime 41 x 1), which we now use; characters whose record
  has no charges get FUN_00562750's random ones.
* After an arrest or a death the character's record names a message list
  to send (the tail's lists [3] and [2]); SP_00's droid sends list 57,
  which moves the tutorial on ("Perfect! Now if only arresting perps was
  that easy, Dredd." and Tek Judge Bellis's objective). Ours sends it
  once, the step after the character is arrested or dies (inferred from
  which characters carry which list).
* F (an arrest) sums the sentence, says Dredd's sentence line (cutting
  his previous line short, as 0x803D does) and shows the rap sheet for
  2.5 s: the name from the names table, at most two charges (a new one
  pushes out the shorter one, FUN_005624B0), the sentence. Laid out as
  FUN_004E0FF0: labels right-aligned at x 0.37, values from 0.39, the
  charges wrapped to 0.79 with 0.01 between them, all in hudcolour at
  1.2 x width / 1280.
* The log has "player speech" and "rap sheet" lines for each.
* Action on a follower (order 0xE on top, SP_00's Tek Judge Bellis)
  toggles following: "Press action to follow" / "to stay", Dredd's
  "follow me" (category 6) or "stay here" (7) line, and the NPC keeps
  within 3 units of the player (docs/SCRIPTING.md section 8).

Placed objects (props, doors, lifts) are now lit the same way from their
own normals and the model lights strongest at the placement (inferred:
the same drawing path as characters). They were a flat 0.55 grey, which
the pixel stage's x 2 made brighter than the original's doors.

Characters in levels are lit as the original's model shader lights the
menu's models (game/ModelLighting): the three strongest level lights at
the character, no ambient, texture x colour x 2. Before this they were
drawn at full brightness.

The log now names every character a challenge reaches and why each did
or did not give up (gave up, not in sight, judge or undead), and what
Action did to a character. Action with nothing under the use ray still
arrests a character who gave up within reach (ours: the droid's model is
short enough for the 2 m use ray to pass over it).

Lip movement: no lip-sync code or phoneme data is in the executable, and
the speech files hold only fmt, data, LIST (and a few cue and JUNK)
chunks: no mouth timing. Every PCChars skeleton has a "jaw" bone (8,
between "eyebrow" and the left clavicle), and the cutscenes carry mouth
and jaw clips (dredd_jaw, dredd_mouth, icarus_mouth_1, female_mouth).
Ours: while a character's line plays, its jaw opens with the voice's
loudness (the RMS of the next 60 ms of the line, x 4, up to 0.35 rad,
smoothed), turned about the line between the clavicles the way that
moves the chin down (game::openJaw). How the original moves the jaw in
play is not traced.

Gloss: the model pixel shader (ps.1.1, text in the executable's data) is
colour = 2 x (light x texture + stage 1 x texture alpha x c0), so a
texture's alpha is its gloss mask: the character textures' alpha averages
15 to 135 (the judges about 77), the arms' 24. Last round took stage 1 to
be \graphics\graphicnovel\specularshader4.dds with c0 = 1; the user's
comparison showed characters far shinier than the original, so the gloss
term is off until stage 1's texture and c0 are traced (the report prints
specularshader4's pixels). The skinned vertex shader's text also sets
stage 1's coordinates to a constant (c11.w); which lines the engine keeps
is not traced (game/ModelLighting.hpp).

## Template names

A template name is `<character>_<weapon>_<behaviour>`, or with two parts
`<character>_<behaviour>`: every two-part name in NPCTemps.asr names a
behaviour (ServingBot_Hangout, UndeadA_Loiter, Judge_Fear), never a
weapon. Reading the second part as a weapon made SP_00's serving droid
armed, and so a perp that attacked the player. The Dark Judges
(Judge_Fear, Judge_Mortis, Judge_Fire, Judge_Death) count as undead.
Factions read from names stay ours until the template's own fields are
traced (docs/REMAINING.md).

## Followers run (round 62, ours)

A character on a follow order (Bellis in SP_00) plays its table's "_run" row
(else "_jog") while it moves after the player, at 4 units a second (the
player's sideways speed, 0x5EFF24); the original's follow update is not in
the export, and the user's play-test shows Bellis running with his arms
going where ours walked.

