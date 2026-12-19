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

Once challenged a character plays its surrender loop ("_surrender_fidget",
the droid's "_Surrendered"); once arrested it stays where it is and plays
"_arrested" (else the surrender loop). Earlier rounds hid arrested
characters after a second and squashed ones with no surrender clip, which
made the droid shrink and vanish. While a character says a line it plays
its "_talk" clip (the droid's "_Chat"); which clip the original plays for
speech is not traced (ours).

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
15 to 135 (the judges about 77), the arms' 24. Ours: stage 1 is
\graphics\graphicnovel\specularshader4.dds (16 x 16, the only texture
named so; inferred), sampled per vertex at (normal . eye, (normal . h)^5)
with h = (eye + strongest light) / 2, and c0 = 1. The skinned vertex
shader's text also sets those coordinates to a constant; which lines the
engine keeps, c11.w and c0 are not traced (game/ModelLighting.hpp).

## Template names

A template name is `<character>_<weapon>_<behaviour>`, or with two parts
`<character>_<behaviour>`: every two-part name in NPCTemps.asr names a
behaviour (ServingBot_Hangout, UndeadA_Loiter, Judge_Fear), never a
weapon. Reading the second part as a weapon made SP_00's serving droid
armed, and so a perp that attacked the player. The Dark Judges
(Judge_Fear, Judge_Mortis, Judge_Fire, Judge_Death) count as undead.
Factions read from names stay ours until the template's own fields are
traced (docs/REMAINING.md).
