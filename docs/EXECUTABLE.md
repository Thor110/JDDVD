# The original executable

The original `Dredd.exe` is a behaviour reference only. We read **names and
numbers** from it (PE header, section table, imported functions, MSVC RTTI
class names, strings) and write down what they tell us here. No code is
copied or translated, and no part of the file goes into the repository.

`asura-tool report` writes an "executable" section with:

- the PE header and sections, with the entropy of each one (packed or
  encrypted sections, such as a DRM wrapper, show up near 8.0);
- every imported function per DLL (which input, timer, audio and graphics
  APIs the game uses);
- every MSVC RTTI type name (`.?AV<name>@@`): the class names of the engine's
  object model;
- ASCII and UTF-16 strings that match gameplay, timing, input and console
  words (jump, gravity, speed, tick, console, ...), with file offsets for
  looking them up in Ghidra.

## The jump bug

Players report that on modern machines the jump key makes a sound but
the player doesn't jump, and that capping the frame rate fixes it. That
fits a jump which is only applied when a key-down edge and a "grounded"
state fall in the same frame, with physics stepped by the variable frame
time. At high frame rates the ground check flickers or the edge is lost.

The reimplementation avoids both by design (`src/game/Character.hpp`):

- the simulation always runs in fixed 1/60 s steps, however fast the
  renderer goes (an accumulator, at most 8 steps per frame);
- a jump press is latched until the next simulation step consumes it, so a
  press between two steps is never lost;
- being on the ground is decided by collision plus a short downward probe,
  so it is stable on slopes and steps.

## Findings (report 23, GOG Dredd.exe)

- 2,224,128 bytes; linker timestamp 2008-11-17, built from
  `D:\code\ASURA_ROOT_DREDDPC\Dredd_PC_Retail_Workspace\Release\DreddPC.pdb`.
  Five ordinary sections (.text, .rdata, .data, .data1, .rsrc) with normal
  entropy: **not packed and no DRM wrapper**, so Ghidra or IDA can load it
  directly.
- No MSVC RTTI type names: it was built without RTTI, so class names have
  to come from strings and code.
- Imports: Direct3D 8 (`Direct3DCreate8`), DirectInput 8
  (`DirectInput8Create`), DirectSound (by ordinal), Bink, WinMM
  (`timeGetTime`, mmio for WAV files), `QueryPerformanceCounter` and
  `QueryPerformanceFrequency`, `GetTickCount`, `Sleep`, WSOCK32 for
  multiplayer and GameSpy. Keyboard state also comes from USER32
  (`GetKeyboardState`, `GetKeyState`).
- Strings show a console (`cl_bShowFPS`, `PrintFPS`, `InvertMouse`,
  multiplayer `mp_*` variables, `ListPlayers`), the player animation set
  ("PRIMARY JUMP AIR", "PRIMARY CROUCH WALK", "PRIMARY RUN", ...), AI
  behaviour names (SeekPlayer, MoveToCover, HoldGround, Runaway, ...),
  HUD textures and the Asura chunk reader's error messages.
- The jump: "PRIMARY JUMP AIR" is an animation state. Nothing yet ties the
  jump to the frame time. Where to look in Ghidra: references to
  `QueryPerformanceCounter` and `timeGetTime` (the frame timer) and to the
  "PRIMARY JUMP AIR" string (the movement state machine).

## Findings from the Ghidra export (report 24)

Behaviour only, in our own words; addresses are for finding the spot again
in Ghidra (GOG build).

**Frame timer** (0x407B10 init, 0x407BE0 per frame, using
QueryPerformanceCounter at 0x46E050):

- Every frame measures the time since the previous one and turns it into
  a frame rate (counter frequency / ticks).
- If that rate is below a floor (constant at 0x5E4528), it is set to 5,
  so one frame never counts for more than 0.2 s.
- The frame step is 1 / rate (0x61F898). The game step (0x61F884) is that
  times a time scale (1.0 normally; slow motion lowers it), and it is used
  everywhere: **the simulation runs on a variable step with no upper limit
  on the frame rate**. At 300 fps every step is 3.3 ms.
- A ten-frame average of the rate is kept for the FPS display.

**Keyboard and mouse** (0x47D530, 0x47D8D0, 0x4081E0, 0x46C2B0):

- Windows messages and DirectInput (mouse, buffered) set two arrays: keys
  down now, and keys pressed since the last frame. The pressed flag is
  latched: a tap shorter than a frame still counts.
- Once per frame, the game's key state is "down now, or pressed since the
  last frame", and the previous frame's state is kept beside it.
- Queries come in three kinds: held; pressed this frame (down now, up last
  frame); and held with auto-repeat after a delay.
- So **input is not where the jump is lost**: a press is always seen for
  at least one frame.
- Mouse movement is turned into a speed by multiplying the frame's mouse
  delta by the frame rate (0x47D510).

**The jump bug, current theory.** Input arrives fine, and the jump sound
plays, so the jump starts. On a variable step with no cap, a jump at
300 fps moves the player up only a few millimetres per step. If the movement
code snaps a character down to the floor when it is within a fixed distance,
or decides "on the ground" with a fixed tolerance, the first step of the
jump never leaves that distance and the jump is cancelled. The next report
lists the float constants in the timer and movement code so we can find
that tolerance. Our engine avoids the whole class of bug with fixed 1/60 s
steps (see above).

**The level renderer (Ghidra export).** Behaviour only, in our words:

- Render state helpers: 0x479920 sets the alpha test (D3DRS_ALPHATESTENABLE)
  with reference 10 and GREATER; 0x478920 switches alpha blending; 0x478940
  picks a blend mode (0 off: ONE/ZERO; 1: SRCALPHA/INVSRCALPHA; 2: ONE/
  INVSRCALPHA? (1/4); 3 and 4: 9/1 and 9/3); 0x478B50 sets texture stage
  modes (mode 1: stage 0 colour MODULATE2X of texture and diffuse, alpha
  MODULATE; stage 1 off).
- The level draw loop (0x472B00) reads each part's material. Material flag
  0x1: a second texture stage in mode 5, no blending. Otherwise flag 0x2
  (tested by 0x472CF0) turns on blend mode 1 and the alpha test; without it
  the surface is opaque. Each part is drawn with DrawIndexedPrimitive
  (D3DPT_TRIANGLESTRIP, part vertexStart, vertexCount, indexStart, count):
  so the count is a triangle count (see FORMATS.md, "Meshes").
- Chunk loaders (0x438260 dispatches by tag): MTRL (0x438F90) replaces the
  current material table with its entries, mapping each texture index
  through the current texture table; TXFL (0x43A4B0) stores texture flags,
  and for version 0 also ORs flags & 0x5E87 into the materials; SKYB is
  read by 0x43A190; the Env resource (0x4839A0) maps every part's material
  through the current material table and fills one vertex buffer (36-byte
  vertices) and one index buffer per object.

**The jump, end to end (report 27 and the Ghidra export).**

1. *Key press.* Jump is binding slot 17 (Space by default; the user saw it
   on the original's controls page). `FUN_004ae5e0` reads it, and a press
   plays one of `dredd_jump_1..3.wav` (speech 0xBBA–0xBBC, or the female
   grunts 0xBC0–0xBC2 for Anderson) with a one-second cooldown. That is
   the "noise": it plays on the key press, before anything checks whether
   Dredd can jump.
2. *Command packet.* `FUN_004ad5a0` turns the same press into bit 0x10 of a
   button word (player controller +0x3C). The word builds up over frames
   and is sent as one command every 1/30 s (timer +0x18 reset to 0.0333,
   message 0x8017 in multiplayer, a local queue of at most 4 otherwise),
   then cleared.
3. *The jump itself.* When a command with bit 0x10 is applied,
   `FUN_004c4c90` jumps only if the physics body's flags (+0x54) have bit 1
   ("touched ground in this move") or bit 2 ("touched ground in the move
   before"), and its own one-second cooldown has run out. The jump changes
   the vertical velocity by 5 (float 0x5E4970; the physics y axis points
   down) and restarts the cooldown.
4. *The ground flags.* The character mover (`FUN_0040f870`) shifts bit 1
   into bit 2 and clears bits 0–4 at the start of every move. It then
   sweeps the body along this frame's displacement, in up to 10 slides.
   `FUN_0040e110` sets bit 1 only when a slide actually hits a surface whose
   normal has y < −0.458 (slopes up to about 63°; below −0.707 also sets
   bit 3, "flat"); steeper hits set bit 4 ("wall"). If the frame's
   displacement is exactly zero, there is no sweep and no contact at all.
   With body flag 0x40 set, a second sweep 0.0201 down (0x3CA4A8C1)
   catches the floor.

So "on the ground" is not a state, it is "a sweep hit the floor in one of
the last two moves". One move happens per rendered frame. **Most likely
cause of the bug** (fits every report, not yet proven by stepping the
code): the faster the frame rate, the smaller each frame's fall towards the
floor, and the more moves can end without a recorded floor hit. If the
two-move window is empty at the instant the 1/30 s command is applied, the
jump is refused and the button word is cleared anyway; the grunt has
already played. A frame cap makes every move fall far enough to hit the
floor, which is why capping works around it. Still to find: the sweep's
contact tolerance (in `FUN_0040e110` and its callers) that decides when a
tiny move counts as a hit.

Our engine avoids it by design: a fixed 1/60 s simulation step, a latched
jump press that waits for the next step, and a ground state that comes from
the collision result of that step (see "Timer" above).

**Animation states.** The player's animation state names (PRIMARY STAND,
WALK, RUN, ..., JUMP AIR) are looked up by name in a table (0x42D560); in
string order JUMP AIR would be state 16.

## Findings from the Ghidra export (report 25)

**Start points** (0x43A290 reads STPS; 0x4C8580 and 0x4C85E0 give a start
point's position and matrix; 0x4DEDC0 chooses one; 0x4DEEE0 places the
player when a spawn message arrives):

- Each STPS chunk fills one slot of a table in the level object: position,
  matrix and a team number. Slots without a chunk sit 0.2 below the origin.
- A player is spawned at a random start point whose team matches theirs.
  In single player every point matches.
- Story levels have exactly two, side by side: one per co-op player. So
  there is in effect one entry point per level, and index 0 is player 1's.
- The matrix becomes angles with yaw = atan2(m[2], m[8]) (0x41D450). Our
  browser used m[6], which mirrored every start point's facing. Fixed.

**Commands** (0x55B930, 0x55B9F0, 0x55B9E0). Characters are driven by a
command block of four 32-bit words, filled each frame by whatever controls
them (the player's keys or the AI) and cleared after use. Commands are
numbered: 0 to 5 go into the fourth word, 6 to 13 into the first, 14 to 19
into the second, the rest into the third. A controller sets a command by
number and the character reads the bits; the previous frame's block is kept
so a command's first frame can be told apart.

**The player's animation states** (0x4BD980; the state lives at +0x130 of
the character and is set through 0x4BC8B0). The table is in reverse string
order: STAND is 0 and JUMP AIR is 16 (0x10), which the head bob (0x4BBE40)
confirms by switching off in that state. From the fourth command word:

- command 2 held, unless already in states 16, 17 or 35 to 37: state 16
  (jump air);
- command 3 newly given: state 17; command 5 newly given: state 18;
- command 4 while in 16, 17 or 18: back to state 0, with one of three
  sounds (ids 0xBBD to 0xBBF) at most once a second.

So in the animation layer the jump is a held command, and leaving the jump
is a separate command that plays a sound. That fits "it makes a noise but
doesn't jump": the jump state is entered and cancelled at once, and the
noise is the cancel. Still to find: what gives command 4 to the player
character, and the movement code's ground tolerance. One controller
(0x4C28D0) gives command 2 only after a button has been held for 0.2 s
of game time and command 4 when it is let go. A step that is too small
(high frame rates) or a press that is too short would both end in the
cancel. That controller may belong to another object; this is not
confirmed yet.

## The level renderer

The level pass is 0x474E00. Before it draws, it sets cull mode 1 through
0x4799A0. That writes Direct3D's cull state (render state 0x16), choosing
clockwise or counter-clockwise by a mirror flag (`DAT_006214d8`). So the
level is drawn with back faces culled. It then walks the Env objects (the
loader 0x4839A0 builds them: 12 bytes each, part count, first part, object
index) and draws an object only when 0x419E50 says it is visible: a
byte per object (`DAT_00621318`) tested against the viewport's bit.

The visibility pass is 0x41A8F0 (always called with two nulls):

1. With the PVS off (`DAT_00613cf0` = 0) every object is visible.
2. Otherwise it clears the marks and asks the object tree for every object
   whose box holds the camera (0x41BA50: min <= p <= max on each axis,
   relative to the object's origin). The callback (`LAB_00419750`) is not
   in the export; we infer that it marks the object and every object on
   its MLIN list (docs/FORMATS.md, *Level visibility*).
3. It then unmarks every object whose bounding sphere fails the view test
   0x41D180. The centre is at +0x10 of the object's 0x28-byte record
   (`DAT_006213cc`) and the radius at +0x1C of its shape.

Ours (`src/game/LevelVisibility.cpp`, used by the Levels view and play):

- Each Env object's box is the box of its vertices in engine space, and
  the sphere is that box's centre and half diagonal (ours: the shape
  record is not decoded).
- When the camera is in no box, the original draws nothing of the level.
  Ours keeps the last set (all objects before the first), so a free camera
  outside the level still sees it.
- The view test is the rasterizer's own view: near plane and four side
  planes, each padded by the radius.
- Which winding is the front is taken from the Env normals (the winding
  most triangles agree with). Only Env triangles are culled; props and
  characters keep both faces until their passes are traced.
- F8 turns all of it off, for comparing (ours).

## Ghidra checklist

For anyone with Ghidra or IDA and their own copy of the game: write down
what the code does and its constants, not the code itself.

1. The main loop: how the frame time is measured and whether it is capped.
2. The player update: how the jump key is read (edge or level), what "on
   the ground" means, and whether the jump only happens when both are true
   in the same frame.
3. Constants: gravity, jump speed, walk and run speeds, player height and
   radius, step height, maximum slope.
4. Where the player is placed when a level starts (which ENTI type).
