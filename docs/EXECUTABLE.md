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
