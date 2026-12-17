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

**A second lead (report 27).** The game's default key layouts put Space on
two binding slots, 15 and 17. Slot 17 is the challenge shout: a press plays
speech 0xBBA–0xBBC with a one-second cooldown (`FUN_004ad5a0`). So with the
default keys every press of Space shouts, whether or not a jump happens.
The "noise" players hear may be that shout, not a jump sound. See
FRONTEND.md, "Default keys".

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
