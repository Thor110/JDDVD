# Front end: menus, profiles and settings

`jddvd --data <game>` now starts the way the original does: the startup
movies, the title screen, then the profile page (every start: the PC game
loads no profile before it), with the `sp_menu`
level slowly panning behind the menus. Starting a story or arcade chapter
shows the loading screen and then drops you into the level in walk mode.
Esc in a level opens the pause menu.

The behaviour comes from the Ghidra export of Dredd.exe (GOG 2.0.0.11). Both
sections below are written in our own words and give the address where each
finding was seen, so it can be checked again. They describe behaviour only:
no code from the executable is copied, and the executable is never read at
run time. Text, fonts and sprites come from your own game data
(`Misc/English.asr`, `Fonts/*.asr`, `Graphics/FrontEnd/*`).

## What is built

| Piece | Source | State |
|---|---|---|
| String table (LTXT v3, 1154 strings in English.asr) | `Chunks.cpp` `decodeLTXT` | done, tested on synthetic data |
| Bitmap fonts (FONT v2): Dredd1_28 for rows, Dredd1_24_Outline for titles; size = screen width × 0.001 | `UiFont.cpp` | done |
| Page system: panel, header bar, corner brackets, 0.75 s out/in transition with a sweep line, 11-row scrolling lists, automatic Back row, value column, toggles, text entry popup | `Menu.cpp` | done |
| Colours: rows 0xFF4DC7FF, focus white, disabled 0x99888888, key names 0xFFF1FD35 | `Menu.hpp` | from the executable |
| Menu sounds: page open 0x7D5, value change 0x7D3, back 0x7D1, start 0x7D7, scroll 0xFF2 | `Menu.hpp` | from the executable, ids resolved through the sound bank |
| Title screen (titl_512.dds, blinking "press" string 0x337 at y 0.92) | `FrontEnd.cpp` | done |
| Profiles: list, new profile (text entry, 32 characters), select, autosave | `Profile.cpp`, `FrontEnd.cpp` | done, our own file format |
| Main, single player, level select (chapter card, difficulty, best rank), load game, options, sound/display, graphics, controls, key bindings, yes/no, credits, pause | `FrontEnd.cpp` | done; see "Provisional" |
| Key rebinding: keys, mouse buttons and the wheel; Esc cancels; a key already in use is taken from its old action | `FrontEnd.cpp` | done |
| Loading screen: chapter image, header and body text, red progress bar at (0.1, 0.9) | `FrontEnd.cpp` | done (the bar is timed, there is nothing slow to load yet) |
| Video: resolution list (4:3 modes at 640×480 or more, as the original) and full screen on "Adjust audio/video", applied with "Accept changes"; Alt+Enter switches full screen at any time | `Engine.cpp` | done |

## Report 27: the menu tables

The front-end section of the report read the item tables, default keys and
value names from Dredd.exe and English.asr. The menus now use them:

| Page | Rows (string id) |
|---|---|
| Main menu, screen 0 (0x614838), title 0x253 | Story 486 → screen 2; Arcade 487 → level select (arcade); Battle 488 → screen 7; Options 489; Exit 490 → "ARE YOU SURE?" 0x359 |
| Story options, screen 2 (0x614938), title 0x209 | Single player 503 → level select (story); Load 517; Host co-op 685, Join co-op 686 (shown disabled) |
| Battle options, screen 7 (0x614E38), title 0x298 | 1 player vs. bots 683, Host multiplayer 75, Join multiplayer 76 (shown disabled) |
| Options, screen 0x0D (0x614A08), title 0x352 | Control options 276 → 0x0F; Adjust audio/video 278 → 0x11; GameSpy default profile 1045 (toggle, disabled: online play is gone); Change Profile name 628 (text entry, 32 characters); Change Profile 696 → 0x12; Save Profile 524; Credits 184 → 0x24 |
| Adjust audio/video, screen 0x11, title 0x34B | Music volume 301, SFX volume 302, Sound output 305 (Stereo 304, Mono 303, Surround 890: table 0x5ED078), Enable subtitles 809, Resolution 306 ("%i x %i"), Full screen (ours), Advanced video options 1022 → 0x25, Accept changes 691, Reject changes 692 (row records 0x614EF0 and 0x614F1C) |
| Advanced video options, screen 0x25 (0x617990), title 0x3FF | Texture resolution 1008 (4 values), Texture filtering 1010 (Bilinear 0x3FB, Trilinear 0x3FC), Anisotropic filtering 1011 (maximum from the device), Anti-aliasing 1014, Gamma 1068 (0..20 steps) |
| Control options, screen 0x0F (0x6145D8), title 0x2B7 | Adjust controls 693 → 0x10; Invert up/down 626; Automatic look ahead 869; Horizontal 985 and Vertical 986 sensitivity (1..40 steps, shown as "%.0f%%", `FUN_00489640`); Crouch mode 870 (Toggle 871 / Hold 872, wraps); Auto aim 893 |
| Adjust controls, screen 0x10 (0x6141B8), title 0x33C | 22 actions, then Set to 3 button default 1049 and Set to 2 button default 1050 |
| Yes/No, screen 0x1A (0x614B40) | Yes 109, No 110 |
| Pause, screen 0x1B, title 0x20D | built at run time; we use Resume 0x202, Restart 0x203, Save 0x204 (disabled), Load 0x205, Options 0x115, Quit game 0x206 |

Other tables: difficulty names 597–599 (0x614798); rank names 729–733,
Cadet to Judge Dredd (0x5ECB8C); arcade index → level number
`11 9 5 6 4 2 3 0 8 10 7 1` (0x5E9FC4); rank score thresholds, four per
level, at 0x5EA1A0 (story) and 0x5EA260 (arcade); splash screens "vug",
"sierra" and "rebel", all movies (0x5ECBF0); text spacing S0 = S1 = 0.

### Default keys

Two English layouts, 29 slots each (0x5F7740 and 0x5F77B4; the French
AZERTY ones follow at 0x5F7828). Slots 0–3 are axes (2 1 0 0).

| Slot | 3 button | 2 button | Menu row |
|---|---|---|---|
| 4 | left mouse | left mouse | Primary fire |
| 5, 6 | wheel up, wheel down | none, right mouse | Prev / Next ammo type |
| 7 | R | R | Reload |
| 8, 9 | 1, 2 | 1, 2 | Weapon 1, Weapon 2 |
| 10 | middle mouse | Q | Toggle aim mode |
| 11–14 | W S A D | W S A D | Forward, Backward, Strafe left, Strafe right |
| 15 | Space | Space | no row found yet |
| 16 | Shift | Shift | Crouch |
| 17 | Space | Space | Jump |
| 18 | F | F | Action |
| 19 | E | E | Challenge |
| 20 | Q | Caps Lock | Grenade |
| 21 | right mouse | C | Melee |
| 22, 23 | Esc, Tab | Esc, Tab | pause, scores (no row) |
| 24–26 | T, Y, U | T, Y, U | Talk, Team talk, Tell |
| 27 | G | G | Drop weapon |
| 28 | ` | ` | Toggle console |

The code that ties each row of 0x6141B8 to its slot runs at start-up and is
not in the Ghidra export. The rows above are matched by what the original's
controls page shows with the default keys (Jump Space, Challenge E, Grenade
Q, seen by the user) and by the code that reads each slot in
`FUN_004ad5a0`:

- slot 17 (Jump): a press plays speech 0xBBA–0xBBC (0xBC0–0xBC2 in another
  state), at most once a second (Ghidra line ~135897). These are Dredd's
  jump grunts: the "noise" of the jump bug.
- slot 18 (Action): calls `FUN_004ab6f0`, which works out a direction from
  the view angles (use what you look at; respawn request in multiplayer).
- slot 19 (Challenge): starts a target search (`FUN_0051eb90`) in single
  player.
- slot 20 (Grenade): held; asks the weapon (virtual call +0x1C).

The next report lists every store into the tables, which should confirm the
rest.

## Provisional

- **Profiles** are saved in our own text format (`profile<N>.cfg` in the
  user's settings folder, or `--profile-dir`), not the original's
  `save<N>.dsg`. They hold the same settings. Profiles from the last
  version get the game's 3-button keys.
- **Layout constants** from 0x5ED95C onwards are printed in the report but
  not yet matched to the drawing code; rows use our spacing.
- **Splash screens** are Bink movies, played by our decoder (sound from track 0).
- **The menu backdrop** uses the first start point of `sp_menu`; the camera
  the original uses there is not found yet.
- **Multiplayer**, **co-op** and **saving** are shown disabled; **Load**
  lists empty slots; the **credits** are not rebuilt yet.
- **Arcade levels**: which `ar_NN` file goes with each level number of the
  arcade table is not confirmed.
- The defaults of Auto aim and the GameSpy row are not known; ours are off.
- **In-game controls**: walk mode reads the profile's bindings for move,
  strafe and jump (keys, mouse buttons or the wheel), and run is always on
  for now. Mouse look turns 0.0025 rad per pixel times the sensitivity
  setting (our scale; the original multiplies a DirectInput axis by
  2 x frame time x sensitivity), honours Invert up/down, and clamps pitch
  to ±1.5 rad as the original does. The mouse is captured (relative mode)
  while a level is playing and released in menus and the pause page.
  Crouch, Action, Challenge, Grenade and the weapon keys have no gameplay
  behind them yet.
- **Resolution**: a new profile (and the first launch) takes the desktop's
  resolution, full screen, borderless on the desktop's own mode. The list
  adds the display's other modes and common 16:9, 16:10 and 21:9 sizes up
  to the desktop's; the original offered 4:3 modes only. Profiles saved
  with our old 800 x 600 window default move to the desktop resolution.
- **Alt+Enter** switches full screen anywhere; the Audio/Video page's
  Full screen row is our addition (the original only lists resolutions).

## Appendix A: menu behaviour notes

Ghidra line numbers refer to the export file (`008ab051-dreddexe`). This file describes behaviour only. It contains no code.

**Read first: what this export cannot give us.** Most menu item lists are *static initialised data* in `.data`
(VA 0x610000–0x61CFFF; it is file-backed because the PE header gives raw == va for `.data`, image base 0x400000).
The C export has functions only, so these tables cannot be read from it. Many small item callbacks are also missing,
because Ghidra never turned them into functions (`LAB_xxxxxxxx`). Section 9 lists every table and label to dump or decompile.
With those dumps, the item labels of the main menu, options, controls and so on can be filled in mechanically.
Everything that *is* code-driven is below.

---------------------------------------------------------------------------------------------------

### 1. Architecture

#### 1.1 Pages ("screens") and the page stack
* Every menu screen is a global singleton page object. Its constructor runs at static-init time.
  The constructor registers the page in a **screen table**, `DAT_00671b10[id]` (id 0..0x26, 39 slots)
  (`FUN_0049db70`, Ghidra line ~123470).
* The page base class (vtable 0x5e833c, ctor `FUN_0046c9f0`) has these fields:
  * +4: *next* page (the transition target).
  * +8: *parent* page (where Back returns).
  * +0xC: the page's *cancel/back message*. The default is a static message at 0x613eb4 or 0x614f48. 0 means Back is disabled.
  * +0x10/+0x14: linked list of child widgets.
  * +0x18..: focused widget for each input device.
  * +0x20: state. 0 = active, 1 = being replaced, 2 = transition in, 3 = transition out, 4 = closed.
  * +0x24: transition timer. +0x28: transition progress 0..1.
* **Active page list.** This is not a strict stack: the list at `DAT_0064458c/DAT_00644590` can hold several pages.
  For example, the menu root/background page 0x16 sits under the current menu page.
  `FUN_0046cf00(page)` appends a page and starts its transition in (state 2).
  Each frame, `FUN_0046cdd0` removes pages whose state is 4 and opens their `next` page.
* **Transition time.** `DAT_00613eb0` is the transition length. It is reset to **0.75 s** every time a list page opens (`FUN_0049e170`).
  In state 2 the progress runs from 0 to 1 over 0.75 s. In state 3 it runs from 1 to 0 (`FUN_0046c7a0`).
  When an outgoing page reaches 4, the next page starts.

#### 1.2 Actions/messages (16-byte record `{kind, a, b, chain}`)
All menu actions are 16-byte message records. Two functions run them, in this order:
first the front-end handler `FUN_00491880`, then the generic handler `FUN_0046cf40`. `chain` (+0xC) points to a further message to run after this one.

| kind | meaning (handler) |
|---|---|
| 0 | no-op |
| 1 | close all open pages, then go to page `a` (`FUN_0046cf40`) |
| 2 | open page `a` *on top* (the other pages stay but are marked "replaced"). Used for popups such as text entry (`DAT_00671ba8` = page 0x26) |
| 3 | go to page `a`. The sender closes, and the new page's parent = sender (**Back returns here**) |
| 4 | go to page `a` without setting a parent |
| 5 | go to page `a`, which inherits the sender's parent (replace in place) |
| 6 | **Back**: close the sender and return to its parent. The front-end handler also plays **sound 0x7D1 at volume 0.7** (`FUN_00491880`) |
| 7 | close all pages (transition out) |
| 8 | close all pages immediately (state 4) |
| 9 | call function `a(senderPage, b)` |
| 10 | call function `a()` |
| 100 (0x64) | **start the game**: close all pages, play **sound 0x7D7 at volume 1.0**, set pending action 100, fade the music out over the transition time (`FUN_00491880`, `FUN_00426fe0`) |
| 0x65 | set game type `b` (`FUN_00484730` → `DAT_00614114`: 0 story, 1 multiplayer, 2 arcade/challenge) |
| 0x66 | set player count `b` (`FUN_00484660` → `DAT_00614108`; allocates profiles) |
| 0x67 | **open screen id `b`** (looks up `DAT_00671b10[b]`). It is sent as kind 3 if there is a sender page, otherwise as kind 2 |
| 0x68 | set the selected chapter/level `DAT_0061410c = b` |
| 0x69 / 0x6A | call `FUN_00485630` / `FUN_00485670`, then close all |
| 0x6B | close all, set pending 0x6B, fade music, `FUN_005662e0`. This means "quit to main menu / end game" |
| 0x6C | close all, set pending 0x6C, fade music. This means "continue / next level" (see `FUN_00491ed0`) |
| 0x6D | close all, set pending 0x6D, fade music. This means **quit the application** (sets `DAT_00671bb8`, which the main loop reads via `FUN_00491550`) |
| 0x6F, 0x70 | close all, set pending 0x6F (restart) / 0x70 |
| 0x74 | close all immediately, then as 0x6D |

The pending action `DAT_00671bb0` is processed once no page remains open, in the per-frame front-end update `FUN_00491ed0`:
* 100/0x73 → start the level (`FUN_004849f0`).
* 0x6B → back to the front end.
* 0x6C → advance to the next chapter if one is unlocked.
* 0x6E → results.
* 0x6F → restart.

#### 1.3 List page ("menu page") – `FUN_0049dd70`, vtable 0x5eda78
`FUN_0049dd70(page, screenId, itemTable, itemCount, titleStringId, onOpenFn, ?, ?, layoutFlags)`:
* **Title.** Text widget at page+0x30. It uses string `titleStringId`, drawn by `FUN_0049df70` with `FUN_0046bfb0(title, id)`.
  The title position comes from `FUN_00491010`: x = 0.5, y = 0.067 + a constant from `.rdata` (`_DAT_005e4750`).
* **Visible rows.** At most **11 rows** (widgets at page+0x298 + i*0x94). Longer lists scroll.
  Four `bird-Arrow.tga` sprites appear as scroll indicators: two up and two down.
  Up arrows (rotation flags 0/2) show when the scroll offset > 0. Down arrows (4/6) show when more than 11 rows remain below
  (`FUN_0049c850`, `FUN_0049d630`).
  Scrolling one row plays **sound 0xFF2 at volume 1.0** (`FUN_0049d630`).
* **Layout flags** (page+0x988):
  * bit0: "value column" mode. Each row has a value at the right. Mouse hit-testing then also covers the value text (type 3) or the toggle icon (type 1). The row background constant changes.
  * bit1: **no automatic Back row**.
  * bit2: two extra fixed rows are appended, from static records 0x614f1c and 0x614ef0 (probably "Accept"/"Cancel"; ids unknown). Cancel message = 0x614f48.
  * With neither bit1 nor bit2: an automatic **Back row** is appended. Its record is at page+0x240: kind 6, label **string 0x5D**.
  * Row count = n (bit1), n+2 (bit2) or n+1 (default).
* **Colours** (`FUN_0049df70`, `FUN_0049d350`, `FUN_0049c1f0`):
  * Normal item: **0xFF4DC7FF** (light cyan-blue).
  * Focused item: **0xFFFFFFFF**.
  * Disabled item (action kind 0, or bound setting missing): **0x99888888** (grey, 60 % alpha).
  * Page title: 0xFF4DC7FF.
  * Key names in the bindings screen: 0xFFF1FD35.
* **Fonts** (`FUN_00491450`):
  * `fonts\Dreddf24.asr` → font **"Dredd1_24_Outline.asr"** (`DAT_00671b08`; titles, loading text, prompts).
  * `fonts\Dredds32.asr` → **"Dredd1_28.asr"** (`DAT_00671b0c`; menu items).
  * Item text size = screenWidth × const `_DAT_005ed978`. Item scale 0.77 (0x3F451EB8) is stored at +0x70.
* **Page panel rectangle** (normalised): x 0.06..0.94, y 0.067..0.932 (`FUN_00490d40`).
  A second rectangle, x 0.06..0.94, y 0.90..0.932 (`FUN_00490d90`), is the footer/help line.
  The footer text widget is created with format flags 0x141, scale 0.75 and colour 0xFFFFFFFF.
  `FUN_00566ff0()` supplies a help string. It is drawn at (0.075, 0.88), white, flag 3, and shrunk to fit (`FUN_0049cd50`).
* **Panel drawing** (`FUN_00491050(alpha)`):
  * A dark translucent quad over the panel rectangle.
  * A corner-bracket frame (`FUN_00490b20`) in 0x4DC7FF with the page alpha.
  * A noise/static overlay. Its texture is `DAT_00614ed4`, with a random UV offset each frame (`FUN_0049cfe0`).
  * A header bar 0.087 high behind the title.
* **Focused-item highlight.** `FUN_00490b20` draws the same corner brackets around the focused item's bounding box (`FUN_0049beb0`).
* On open (`FUN_0049c8c0`):
  * Plays **sound 0x7D5 at volume 0.5**.
  * Starts a looping ambience **0x7D4** (`FUN_00429990`) only when `DAT_0066c0d0 == 4`.
  * Resets the transition.
* On close (`FUN_0049c9a0`), the looping 0x7D4 stops if the pending action is 100/0x6B/0x6C/0x6D/0x70.

#### 1.4 Item record (0x2C bytes) – built by `FUN_00489a30`
| off | field |
|---|---|
| +0x00 | action kind (see 1.2). **0 = item disabled/greyed** |
| +0x04 | action a (function pointer for kind 9/10) |
| +0x08 | action b (argument / screen id for 0x67) |
| +0x0C | chain (next message) |
| +0x10 | optional literal UTF-16 label pointer. If 0, the label is `LTXT[+0x18]` (`FUN_0049df70`) |
| +0x14 | value display string (type 1/3) **or** pointer to a wide-string table (type 4) |
| +0x18 | label LTXT id |
| +0x1C | widget type: **0 button, 1 toggle, 2 text entry, 3 numeric/cycle value, 4 string-list cycle** |
| +0x20 | pointer to the bound storage (byte for type 1, u32 index for 3/4, wchar buffer for 2) |
| +0x24 | max index (type 3/4) or max length (type 2) |
| +0x28 | flags. bit0 = wrap around; bit2 = silent (no click sound); 0x8/0x10 = text-entry options (0x10: on confirm do not run the item action) |

Widget behaviour (`FUN_0049c480` input, `FUN_0049beb0` draw, `FUN_0049c230` refresh):
* **Type 1 (toggle).** Activate or left/right flips the byte. The value is drawn as a sprite, `option_on.tga`/`option_off.tga` (pointer table 0x614ecc/0x614ed0), at x = 0.87.
* **Type 3/4 (cycle).**
  * Left decrements and right increments, from 0 to max. With wrap set, it wraps; otherwise it clamps.
  * Each change plays **sound 0x7D3 at volume 1.0** (unless flag bit2 is set) and sends the item's message chain (usually a "value changed" callback).
  * While the item has focus, `bird-button_-.tga` and `bird-button_+.tga` appear left and right of the value. Both are 1.0 × 1.36 scale (0x3FAE147B) and tinted 0xFF4DC7FF. Clicking them with the mouse also changes the value.
  * Type 3 draws its value text (+0x14) right-aligned at x = 0.89. It shrinks when wider than 0.27.
  * Type 4 draws the current list string at the item position, shrunk when wider than 0.46.
* **Type 2 (text entry).** Activate calls `FUN_0049d210`. That sets up the text-entry popup with the item's label, buffer and max length (`FUN_0049e940`) and opens page 0x26 on top (message kind 2).
  On confirm (`FUN_0049c750`) the popup goes back and the item's action runs. Toggle 0x614f5c = cancelled, which sends Back instead.
* **Type 0 (button).** Activate sends the item's message (+0..+0xC) with the page as sender.

#### 1.5 Input
* Input devices are `DAT_006856b0[0..DAT_00617a7c-1]` (one per local player). Each device has a key-config record: up (+0xC), down (+0x10), left (+0x14), right (+0x18), accept keys (+0, +4), autorepeat delay/rate (+0x1C/+0x20), and two keys (+0x2C, +0x30) that report "scroll up/down" (`FUN_00566300`, `FUN_005663d0`, `FUN_00566760`).
  Key state uses `FUN_0046c2b0`: mode 0 held, 1 newly pressed, 2 pressed-with-autorepeat.
  **The default key codes are in static data** (see section 9).
* **Navigation** (`FUN_0049d6b0`):
  * Up/down moves to the previous/next *enabled* row. Disabled rows (kind 0) are skipped.
  * Moving past the first or last visible row scrolls by one when more rows exist. Otherwise focus stops; there is no wrap.
  * Left/right is passed to the focused widget (cycle/toggle).
* **Mouse.** A pointer sprite (texture named in the device config; the known asset is `\frontend\arrow.dds`) starts at (0.5, 0.5). Mouse axes × speed move it, clamped to 0..1 (`FUN_00566560`, `FUN_005665b0`, `FUN_00566680`).
  Each frame the page asks the device which widget is under the pointer (vtable +0x24). Hovering focuses that widget; accept activates it (`FUN_0046c7a0`).
  The scroll keys, or the pointer above or below the list area, scroll the list.
* **Back.** If the page has a cancel message (+0xC) and the device's cancel input fires, that message is sent (`FUN_0046c7a0`). The usual cancel message is kind 6 (Back, sound 0x7D1).
* "Press any key" detection: `thunk_FUN_00408340` (any key in the key table newly down).

#### 1.6 Sounds (UI sound bank ids; `FUN_00429940(id, volume)`)
| id | when |
|---|---|
| 0x7D1 (2001) | Back (message kind 6), vol 0.7 |
| 0x7D3 (2003) | value changed on toggle/cycle, vol 1.0 (0.7 in the network page `FUN_00567730`) |
| 0x7D4 (2004) | looped ambience while a page is open (only when `DAT_0066c0d0 == 4`). The scan-line effect also modulates its volume |
| 0x7D5 (2005) | page opened, vol 0.5 (`FUN_0049c8c0`, `FUN_0049d0b0`) |
| 0x7D6, 0x1789 | used by the results/unlock screen `FUN_0048d260` |
| 0x7D7 (2007) | start game (message 100), vol 1.0 |
| 0xFF2 (4082) | list scrolled by a row |
| no explicit focus-move sound found in decompiled code; may be in an undecompiled label |

#### 1.7 Screen effects
* `transition_line.tga` (sprite `DAT_0067ca08`, 1.05 × 1.36 scale, white) and `scan_line.tga` (`DAT_0067ca68`) are global sprites (static init `FUN_005d9440`/`FUN_005d9480`). `FUN_0049ce60` animates them every frame:
  * While a transition runs (`DAT_00614ed8` in (0, 1)), the transition line is drawn at x = 0.5 with y = the transition progress (it sweeps down the screen).
  * Otherwise a timer runs. After an idle interval (`.rdata` `_DAT_005ed9dc`), the scan line sweeps from top to bottom over `_DAT_005ed9e0` seconds (y = t × k), then the timer resets. The 0x7D4 ambience is modulated by the sweep.
* Loading screen (`FUN_00492460`, `FUN_00491620`, `FUN_00491760`):
  * Full-screen image:
    * `\frontend\loading\ch%u.dds` for story chapters 0..11.
    * `loading.bmp` for other single-player levels.
    * `darkjudg.dds` when `DAT_00671bbd` is set.
    * `titl_512.dds` at boot, before a profile exists.
    * `loading.dds` otherwise.
  * Red progress bar at (0.1, 0.9), size 0.8 × 0.04, colour 0xFFAA0000. Caption = string **0x208**, in the outline font.
  * Header text (string `DAT_00671bac`) in a box (0, 0)–(1, 0.15), white, flags 0xC5.
  * Body text (`DAT_00671b04`) in a box (0.05, 0.15)–(0.95, 0.9), colour 0xFF7FFFFF, flags 0x1C3.
  * Story chapter n: header = string 0x30E + 2n, body = 0x30F + 2n.
  * Arcade level n: header 0x2DE + 2n, body 0x2DF + 2n.
  * Multiplayer: game-mode name/description (`FUN_00553430`/`FUN_00553520`, section 7).

---------------------------------------------------------------------------------------------------

### 2. Boot flow
1. **Language.** Read HKLM `Software\Rebellion\Dredd` value **"Language"** (DWORD). If it is missing, create it with 0.
   Accepted values: 0 English, 1 French, 3 Italian, 4 Spanish. Anything else becomes 0. German = 2 and Russian = 5 exist in the loader but are rejected on PC.
   Then load `misc\<lang>.asr` and `misc\cstext\cs_<xx>.asr` (`FUN_00565060`, `FUN_00492d50`).
2. **Front-end resources** (`FUN_00491450`): `graphics\frontend\menus.asr`, both fonts, then the texture reload `FUN_004077f0`.
3. **Splash sequence** (page object `FUN_00490420`, global `DAT_00671b74`; update `FUN_004905a0`):
   * Three entries from the `.rdata` table **0x5ECBF0**. Each entry is 16 bytes: {name ptr, width, height, isMovie byte at +0xC}.
   * An image entry is shown full-screen with letterboxing for its aspect (`FUN_00490490`) and fades in and out (fade constants in `.rdata` 0x5ecbd4..0x5ecc58).
   * A movie entry plays `FMVs//<name>.bik` (`FUN_00565ff0`).
   * Any key shortens an image entry and skips the rest of the sequence (`DAT_00671900`). A key during a movie ends that movie only: the skip check compares the movie function's result with 3, and it returns only 0, 1 (could not open) or 2 (ended by a key).
   * After the third entry, `FUN_00492820` runs. The entries (read from the user's exe by the report) are **"vug", "sierra" and "rebel", all movies**; a movie that will not open is passed over.
   * Ours: the window keeps its size and the movie is drawn centred and scaled (the original resizes its window to the movie). A movie our decoder cannot decode is passed over like a missing one.
4. **Title / "press start"** (`FUN_00492820` second call):
   * Sets title mode `DAT_00671bbb = 1`.
   * Draws the loading screen with `titl_512.dds` while it loads `graphics\frontend\levels.asr` and `graphics\frontend\skins.asr`.
   * Opens the menu root page (`DAT_00671b68`, screen slot 0x16, `FUN_00490b00`) and sets state 0x71.
   * In state 0x71 (`FUN_004926b0`), the title image stays up and string **0x337** blinks at (0.5, 0.92), white, flags 0xC5. The blink toggles every `_DAT_005ecd70` s (`FUN_004914e0`).
5. **Any key** (`FUN_00491ed0`, state 0x71):
   * If no profile is loaded, open the **profile page (slot 0x12)** in "first run" mode (`DAT_00676eb0 = 1`). Its Back is disabled, and the last row is "Quit" (string 0x1EA) instead of Back.
   * On the PC nothing loads a profile before this point (`DAT_0061415c` is set only by the profile page, `FUN_004846e0`; the start-up path that loads one, `FUN_00564f40`, runs only when `DAT_00614122` is set, which the PC game leaves clear), so the profile page comes up at every start. We used to pick the last profile instead; that is gone. The window still opens with the last profile's video settings (ours).
   * Otherwise, open **screen 0** (main menu). Exceptions: after finishing the game (chapter 0xC) open **0x24 (credits)**; after a level result request open 0x15; network sessions open 8 or 0x20.
6. The 3D background level `envs\sp_menu.pc` is returned by `FUN_00566f90` (the menu level name). The PC export has no direct caller and no "cam N" strings, so **how cameras are picked per screen could not be determined**.

---------------------------------------------------------------------------------------------------

### 3. Screen inventory (slot = `DAT_00671b10[id]`, global at 0x671B10 + 4·id)
| id | ctor | base | title LTXT | items table / count | flags | identified purpose |
|---|---|---|---|---|---|---|
| 0x00 | FUN_004927f0 | list | **0x253** | static 0x614838 ×5 | 2 (no Back row) | **Main menu** (5 rows; contents in static data) |
| 0x01 | FUN_0048f690 | custom | – | built in FUN_0048fc80 | – | **Chapter / level select** (carousel; story difficulty) |
| 0x02 | FUN_00491ea0 | list | 0x209 | static 0x614938 ×4 | 0 | sub-menu (likely Single-player: 4 rows + Back) |
| 0x04 | FUN_00499ca0 | custom | – | – | – | multiplayer helper page (left/right arrows at (0.1, 0.5) and (0.9, 0.5)) |
| 0x06 | FUN_00568440 (via FUN_0048bb20) | info | – | – | – | network/info page |
| 0x07 | FUN_00499c70 | list | 0x298 | static 0x614e38 ×3 | 0 | multiplayer sub-menu |
| 0x08 | (n/a) | – | – | – | – | network lobby target (opened when `DAT_00614122` is set) |
| 0x09+n | FUN_0049a3d0 | custom | – | – | – | multiplayer player-slot pages |
| 0x0D | FUN_00493bc0 | list | **0x352** | static 0x614a08 ×7 | 0 | **Options** root (see 4.3) |
| 0x0E | FUN_00489c20 | list | – (sets 0x278 on open) | built in FUN_00489c70 | 0 | per-player profile list ("Player %d", string 0x277) |
| 0x0F | FUN_00489990 | list | **0x2B7** | static 0x6145d8 ×7 | 5 | **Controls** options |
| 0x10 | FUN_004899c0 | list | **0x33C** | static 0x6141b8 ×24 | 5 | **Key bindings** (24 rows) |
| 0x11 | FUN_00493b60 | list | **0x34B** | runtime 0x676310 × `DAT_00674f94` | 5 | **Game/Video/Sound options** (values in FUN_00492f20) |
| 0x12 | probably FUN_00494d30(this, 0x12) (no direct caller exported) | list | 0x280 (likely) | built in FUN_00494750 | 3 | **Profile select / create** |
| 0x15 | FUN_0048c950 | custom | – | – | – | **level results / statistics** (FUN_0048ca20) |
| 0x16 | FUN_00490b00 | root | – | – | – | **menu root / background** (always opened under menus and in-game menus) |
| 0x17 | FUN_0049efa0 | message | – | – | – | message box (two lines at y 0.5 and 0.8, flags 0xC5; text via FUN_0049ede0) |
| 0x1A | FUN_00493b90 | list | **0x294** | static 0x614b40 ×2 | 2 | **Yes/No confirmation** (message text set by FUN_004933c0) |
| 0x1B | FUN_0048c2b0 | list | **0x20D** | runtime (FUN_00565e00()+9 rows) | 2 | **In-game pause menu** |
| 0x1C | FUN_0048c280 | list | 0x33E | none | 1 | in-game page (value-column style) |
| 0x1D | FUN_0048d6b0 | tab page | – | – | – | in-game second tab (opened from the pause menu's side arrows; key binding +0x64 in SP). Ours: built, pauses, shows the objectives list |
| 0x1E | FUN_0048def0 | list | 0x273 | runtime | 2 | **death / mission-failed menu** (opened when the player dies, FUN_004ad5a0) |
| 0x20 | FUN_00567960 | info | – | – | – | network connection status (strings 0x412, 0x27A, 0x46A–0x46F, 0x2B2, 0x47E, 0xA2, 0x40E) |
| 0x21 | FUN_0048c5a0 | tab page | – | – | – | multiplayer in-game scoreboard tab (side arrows go to 0x1B) |
| 0x23 | FUN_0049bc90 | list | **0x35E** | built in FUN_0049b950 (10 slots) | 1 | **Load / Save game slots** |
| 0x24 | FUN_0048a920 | custom | 0x3D2 | – | – | **Credits** (plays music track 0x1F) |
| 0x25 | FUN_00565c00 | list | **0x3FF** | static 0x617990 ×5 | 5 | **Graphics (display) options** |
| 0x26 | FUN_0049ec60 (slot via DAT_00671ba8) | popup | – | – | – | **text-entry popup** |
| — | FUN_0048a6f0 | custom | – | 45 keys | – | on-screen keyboard (pad-style name entry) |
| — | DAT_00678eb0 (FUN_00495ee0) | list | 0x4E | runtime | 1 or 3 | **Multiplayer game setup** (section 7) |

Slots not listed (3, 5, 0x13, 0x14, 0x18, 0x19, 0x1F, 0x22) have no constructor among the decompiled functions.

---------------------------------------------------------------------------------------------------

### 4. Screens in detail

#### 4.1 Main menu – screen 0 (`FUN_004927f0`, vtable 0x5ecee0)
* Title LTXT **0x253**. Five rows from static table **0x614838**. Flags 2, so there is no Back row.
* Reached after the title screen when a profile is loaded. It is also the default target after a game ends.
* Escape behaviour depends on the cancel message stored at page+0xC: the static default at 0x613eb4, or one assigned by the vtable open function. Quitting the game is done by a row that leads to the Yes/No page 0x1A.
* Two decompiled callers prepare confirmation dialogs with message **0x359**: `FUN_00492a20` and `FUN_0049a220`. They open the dialog (`FUN_004933c0` stores the text, then 0x67 → 0x1A). Yes then sends message **0x6D** (`FUN_00492c30`, quit). No sends Back (`FUN_00492c60`). Conclusion: **0x359 is "Are you sure you want to quit?"**, and some main-menu row leads to it.
* Other actions defined next to the main menu, which its rows almost certainly use:
  * `FUN_00492a90`: one player, game type 2 (arcade/challenge), open screen 1 (level select).
  * `FUN_00492b10`: open screen 0x23 in load mode.
  * `FUN_00492b50(?, mode)`: sets 1 player, `DAT_00614118 = 1`, `DAT_00614140 = (mode == 1)`; for mode ≠ 1 it opens a network session (`FUN_0043f330`). Probably a LAN host/join entry; uncertain.
  * `FUN_00492e90(arg)`: open the profile page 0x12 in mode 2 (arg 0), or save the profile (arg 1).
* **To fill in:** dump 0x614838 (5 × 0x2C bytes) to get labels and actions (section 9).

#### 4.2 Chapter / level select – screen 1 (`FUN_0048f690`; open `FUN_0048fc80`; draw `FUN_0048ef10`; input `FUN_0048f410`)
* Horizontal carousel of chapter/level cards. `bird-Arrow-left.tga` arrows sit at **(0.1, 0.5)** (pointing left) and **(0.9, 0.5)** (mirrored, flag 2), at scale 1.0 × 1.36. Vertical arrows sit at (0.5, 0.23) and (0.5, 0.85) (flags 10/8).
  The left arrow shows when the index > the first unlocked, and the right arrow when the index < the last (`FUN_0048f990`). Left/right sends the arrow's message: `LAB_0048f2d0` with arg 0 or 1 = previous/next.
* A card sprite (page+0x140) is centred at **(0.5, 0.35)** in story/MP and **(0.5, 0.5)** in arcade.
* **Back** row (string **0x5D**) at **(0.5, 0.825)**.
* **Story** (`DAT_00614114 == 0`):
  * The available chapters are 0 .. highest chapter with any completion (`FUN_004af720` over 11 chapters), plus one.
  * Three **difficulty rows**, labels from static `DAT_00614798[0..2]`, at x = 0.73, y stepping by a constant. Each row's action is `LAB_0048f340` with arg = difficulty 0..2.
  * Under the card, at y = 0.76: string **0x336** at the left and the best rank for the chosen chapter/difficulty at the right. The rank name comes from the `.rdata` table 0x5ECB8C[rank]; no rank uses string **0x5F**.
* **Multiplayer**: the maps are those of the chosen game mode (`FUN_005538e0()` maps). A **"Select" row (string 0x5C)** at (0.5, 0.23) runs `LAB_0048f5c0` with arg pointer 0x6147b4. For game mode 0xB the description strings come from the `.rdata` table 0x5ec95c, otherwise from 0x5ec988.
* **Arcade** (`DAT_00614114 == 2`):
  * Only arcade levels unlocked in the profile are listed (`profile+0x1CC + 8·lvl`).
  * The level title is string **0x32A + level**, in a box (0.3–0.7, 0.5, 0.8).
  * Best score: string 0x336 plus the rank name from `FUN_00488c00(score)`. Ranks use the thresholds `.rdata` 0x5ea1a0 (story) or 0x5ea260 (arcade), 4 thresholds per level.
  * The Select row runs `LAB_0048f3b0`.

#### 4.3 Options root – screen 0x0D (`FUN_00493bc0`, vtable 0x5ED0xx)
Title **0x352**, 7 rows (static table 0x614a08), flags 0, so a Back row (0x5D) is appended. Labels are static, but the **actions were recovered** from the static initialiser `FUN_005d8e10`:
| row | action | meaning |
|---|---|---|
| 0 | kind 9 → `LAB_00492de0` (arg 0) | (not decompiled) |
| 1 | 0x67 → screen **0x11** | options page 0x11 (game/sound/video values) |
| 2 | kind 10 → `LAB_00569a90` | (not decompiled; PC-specific, e.g. Graphics page 0x25 or controls) |
| 3 | kind 9 → `LAB_00492d10` | (not decompiled) |
| 4 | kind 9 → `FUN_00492e90`, arg 0 | **Change profile** → profile page 0x12 in mode 2 |
| 5 | kind 9 → `FUN_00492e90`, arg 1 | **Save profile** (`FUN_00569710`) |
| 6 | 0x67 → screen **0x24** | **Credits** |

#### 4.4 Options values page – screen 0x11 (`FUN_00493b60`, title 0x34B, flags 5)
* The rows are built at run time into 0x676310. The builder is not decompiled.
* The value texts are formatted by `FUN_00492f20`, in this order:
  * `"%.0f%%"` → `DAT_00674e40`
  * `"%.0f%%"` → `DAT_00674e68`
  * a choice string `LTXT[ table 0x5ED078[DAT_00674e2c] ]`
  * a formatted value (format at `.rdata` 0x5E524C) → `DAT_00674e90`
  * **`"%i x %i"`** → `DAT_00674eb8` (screen resolution)
  * `"%.0f%%"` → `DAT_00674ee0`
  * `"%.0f%%"` → `DAT_00674f08`
* Likely mapping, from the profile fields of section 5: music volume, SFX volume, speaker mode, (?), resolution, mouse X sensitivity, mouse Y sensitivity. **Labels need the dump.**
* Resolution choices: every adapter mode with **width ≥ 640, height ≥ 480, exactly 4:3, format 0x16 (X8R8G8B8)**, deduplicated (`FUN_00567030` → `DAT_00674f90` / count `DAT_00674f34`).

#### 4.5 Graphics options – screen 0x25 (`FUN_00565c00`, title **0x3FF**, flags 5, 5 rows at 0x617990)
* On open (`FUN_00565a10`), working copies are taken from the profile. On change, `FUN_005658b0` refreshes the value strings:
| row (record addr) | profile field | values / strings |
|---|---|---|
| 0 (0x617990) | +0x234 texture detail, 0..3 (default 3) | value text = LTXT **0x432, 0x3F9, 0x433, 0x3FA** for 0..3. Applied as a texture mip bias: 0 → drop to 8 levels, 1 → 9, 2 → 10, 3 → full (`FUN_00472280`) |
| 1 (0x6179BC) | +0x23C bool (default 1) | LTXT **0x3FB** (off) / **0x3FC** (on). Applied by `FUN_00472070` → `DAT_00613f1c` (probably v-sync or a similar render toggle) |
| 2 (0x6179E8) | +0x240 int 0..max (default 0) | max = `FUN_00472270()` (stored at record +0x24). Applied by `FUN_00472300` (≤ device limit `DAT_00655144`; probably anisotropic filtering level). Value text uses format 0x5EC6E0 |
| 3 (0x617A14) | +0x24C antialias mode (default 0) | only modes 0..4 that pass `FUN_004721f0` are listed. Text = LTXT **0x3F7 (none), 0x434, 0x435, 0x436, 0x437**. Applied with `FUN_00472090` (multisample type) |
| 4 (0x617A40) | +0x250 brightness/gamma float (default 0.5) | shown as `"%.0f%%"` (value × const 0x5e83c0). Applied with a gamma ramp (`FUN_004720b0`) |
* Fields +0x238 (default 1), +0x244 (0) and +0x248 (1) are copied too but have no row here.
* Changing the resolution or adapter calls `FUN_00472f50(w, h)` when the profile is applied (`FUN_0056d4f0`).

#### 4.6 Controls – screen 0x0F (`FUN_00489990`, title **0x2B7**, 7 rows at 0x6145d8, flags 5)
* Actions from the static initialiser `FUN_005d84e0`:
  * row 0: kind 9 `LAB_004896f0`
  * rows 1, 2, 6: kind 10 `LAB_00489b40`
  * row 3: kind 9 `LAB_004896e0` arg 0
  * row 4: kind 9 `LAB_004896e0` arg 1
  * row 5: kind 10 `LAB_00489600`
* `FUN_00489640` formats two **"%.0f%%"** values (`DAT_0066c578`, `DAT_0066c640` = mouse sensitivity X/Y; source `DAT_006141a0`/`DAT_0061419c`, forced ≥ 1).
* `InvertMouse` is a console command (`FUN_0055cc20`); profile bytes +0x7C..+0x7E hold the per-player booleans. +0x7C is read in camera code as "invert Y" (`FUN_00485d10`).
* Expected rows: Configure keys (→ 0x10), invert mouse, mouse sensitivity X/Y, (auto-reload `cl_bAutoReload`?), restore defaults. **Confirm with the dump.**

#### 4.7 Key bindings – screen 0x10 (`FUN_004899c0`, title **0x33C**, 24 rows at 0x6141b8, flags 5; draw `FUN_004897a0`)
* Each row whose action function is `LAB_00489590` binds an action index `b` (0..0x1C). The bound key for action i is `DAT_0066c708 + 4i` (`FUN_00489360`).
* The key name (`FUN_00566b40(key, buf)`) is drawn right-aligned at **x = 0.887**, colour **0xFFF1FD35**, shrunk when too wide.
* While waiting for a key (`DAT_00614198` = action being rebound), its key name blinks with period `_DAT_005ea4e4`.
* There are 29 bindable actions. Defaults come from `FUN_00565510(player, 0)` and are copied into profile +0x08..+0x7B.

#### 4.8 Profile select/create – screen 0x12 (open `FUN_00494750`, title 0x280, flags 3)
* One row per existing profile (up to `DAT_006783bc`). Label = `LTXT[0x28F]` formatted with the profile name; action `LAB_004946f0` with arg = index.
* **"New profile" row** (LTXT **0x20B**): type 2 text entry into `DAT_00676e68`, max 0x20 chars, action `LAB_00494e10`. When there are already 10 profiles, the row instead runs `LAB_004941e0`.
* Last row: **Back (0x5D)**, or on first run **"Quit" (0x1EA)**, which runs `FUN_00494160`: Yes/No dialog 0x1A with text **0x359**.
* Creating a profile (`FUN_004940a0`): the text-entry popup title is LTXT **0x274**, max 0x20 chars. Confirm (`FUN_00493ff0`) copies the name into profile +0x130 (and a 13-char copy at +0x272), marks the profile dirty and saves (`FUN_00569a50`).
* Deleting a profile is confirmed by `FUN_00494590` (Yes/No with 0x359 text slot, mode 6).

#### 4.9 Load / Save – screen 0x23 (`FUN_0049bc90`, title **0x35E**, flags 1; build `FUN_0049b950`)
* Ten slots. Saves are `save%u.dsg` files listed with `FindFirstFile("*.dsg")`. Each entry is 0x6E bytes: file name, UTF-16 save name, and date/time formatted `%02i/%02i/%02i` and `%02i:%02i:%02i` (ids near line 267850).
* **Load mode** (`DAT_0067be38 == 0`): existing saves are buttons (`LAB_0049b860`). Empty slots show **0x37B** ("Empty") and are disabled.
* **Save mode** (`DAT_0067be38 == 1`): every slot is a **type 2 text entry** (max 0x16 chars, flag 0x10). Empty slots show 0x37B.
* Opened by `FUN_00492b10` (load) and `FUN_0048b0a0(sender, mode)`.

#### 4.10 Yes/No confirmation – screen 0x1A (`FUN_00493b90`, title **0x294**, 2 rows at 0x614b40, flags 2; open `FUN_004932b0`)
* The question text is passed in through `FUN_004933c0(text, yesMessage16, focusNo, …)` and replaces the page title. Focus starts on **No** when the third argument is set.
* The two rows run the Yes message stored at 0x676e40 and Back (No). Labels are static (likely Yes/No).

#### 4.11 Text-entry popup – page 0x26 (`FUN_0049ec60`; draw `FUN_0049ea20`)
* `large_box.tga` at (0.5, 0.525) and `text_entry_insert.tga` at (0.5, 0.57). Both use scale 1.5 × 2.04 and tint 0xBBFFFFFF.
* Prompt string (`DAT_0067cb34`) centred at x = 0.5.
* The edit text is clipped to x 0.245..0.755 at y = 0.545, colour 0xFF4DC7FF. It scrolls horizontally to keep the caret visible.
* Caret `|` blinks with period `_DAT_005edb18`. Max length = `DAT_0067cb28`.

#### 4.12 On-screen keyboard (`FUN_0048a6f0`, `FUN_0048a5f0`, `FUN_0048a220`)
* 45 keys in a 9 × 5 grid. Cells 0..25 are 'A'–'Z' (lower case when the shift toggle is off). Cells 26..40 come from the `.rdata` character table 0x5ea4ea.
* Special cells: 41 = LTXT **0x129**, 42 = caps toggle (two sprites), 43 = LTXT **0x355**, 44 = LTXT **0x122**. These are probably Space, Delete and Done.
* Each key runs `LAB_0048a300` with its character code.

#### 4.13 Credits – screen 0x24 (`FUN_0048a920`; open `FUN_0048a940`; close `FUN_0048a9a0`)
* Title LTXT **0x3D2**.
* On open, music track **0x1F** starts (looping, 0.5 s fade) unless the page came from the options page 0x0D. On close, the music fades out over 0.5 s.

### Menu music (report 35)

The title screen and the menus play **track 24, `tension\orchstr1`**,
looped, fading in over 0.5 s, whenever no track is playing: a page method
at 0x490FE0 (not in the Ghidra export; found by the report's scan of the
machine code) checks it while the page is active or opening. Starting a
game fades it out over the transition time `DAT_00613eb0`, which holds
1.0 in the file (report 36); list pages later set it to 0.75.
Ours: the check runs once per visit to the title and menus, not every
frame, and on the title and every out-of-game page because the page
classes that run it are not named yet. The results screen (0x15) plays
track 41, `tension\complete`, not looped, fade 0.5 (report 36; we have
no results screen yet).

The music player is fed (Bink audio decoded about a second ahead) once per
frame. Until this round it was fed only while the menu backdrop or a level
was drawn, so on the title screen, reached early by skipping the intro
movie, the track played its first second and stopped. The engine now
feeds it every frame on every screen.

Until this round the game (unlike `--browse`) never listed the loose `.bik`
files, so every music track, the credits' included, was "not found" in
play. The engine now lists them at start, and `--verbose` logs each track
it starts or cannot find.
* Opened from Options row 6 and automatically after finishing the story (chapter 0xC).

#### 4.14 In-game menus (opened from gameplay; `FUN_00487790`, `FUN_00485c10`)
* Opening any in-game menu pauses the game (`FUN_00486240`), pauses sounds (`FUN_00428640`, `FUN_00426f60`, `FUN_004285b0`), pushes the root page 0x16 and then pushes the menu.
* **Pause** (player binding +0x60) → **screen 0x1B**, title **0x20D**:
  * Left/right `bird-Arrow-left.tga` tabs at (0.03, 0.5) and (0.97, 0.5) switch to the second tab: 0x1D in story, 0x21 in multiplayer.
  * The `bird-*` sprites (and the menus' other named sprites) are cells of the TTXT atlas in `graphics/frontend/menus.asr`; a widget keeps the hash of the name (0x46B2E0, as `textHash`). Our menu texture cache looks a name up in the atlases first, then as a texture of its own.
  * Back/cancel = the static message at 0x614758 (resume).
  * Rows are built at run time; FUN_00565e00 returns 0 on PC, so the pause menu has 9 row slots.
* Binding +0x64 → screen 0x1D (story) or the MP scoreboard 0x21.
* Player death → screen **0x1E** (title 0x273).
* Level end → results **0x15** (`FUN_0048ca20` draws strings 0x22C, 0x22E, 0x22F, 0x3D3, 0x3E2, 0x386, 0x230, 0x379, 0xCD, 0x231). The page's cancel action is 0x6C (continue).
* Leaving the game sends 0x6B; quitting the application sends 0x6D (see 1.2).

---------------------------------------------------------------------------------------------------

### 5. Settings storage – the profile (0x290 bytes, version 0x2A; defaults `FUN_004af280`, copy `FUN_004af750`, apply `FUN_004af490`/`FUN_0056d4f0`)
| offset | type | default | meaning |
|---|---|---|---|
| +0x000 | u32 | 0x2A | version |
| +0x005 | u8 | – | dirty flag (save needed) |
| +0x008 | 29 × u32 | `FUN_00565510(player, 0)` | key bindings |
| +0x07C/+0x07D/+0x07E | u8 | 0 | control toggles (+0x7C = invert look Y) |
| +0x080/+0x084 | f32 | 1.0 / 1.0 | sensitivities (X/Y) |
| +0x088/+0x08C | u32 | **800 / 600** | resolution |
| +0x090 | f32 | 1.0 | volume channel 1 (`FUN_00427c50(1, v)`), probably music |
| +0x094 | f32 | 1.0 | volume channel 0, probably SFX |
| +0x098 | u32 | 0 | audio output mode (`FUN_00427c10`) |
| +0x09C | f32 | 1.0 | ? |
| +0x0A0 | 12 chapters × 3 difficulties × i32 | −1 | best rank per chapter/difficulty (−1 = not completed) |
| +0x130 | wchar[32] | "Judge Dredd" (player 0) or LTXT 600+n | profile/player name |
| +0x170 | 64 × u8 | a few set | cheat/extras unlock flags (reward kind 1) |
| +0x1B0/+0x1B4/+0x1B8 | u32 | 0 / 12 / 0 | ? |
| +0x1BC | 13 × u8 | 0 | extras unlock flags (reward kind 0; flag 6 gates the MP row 0x3DE) |
| +0x1CC | 12 × {u8 unlocked, f32 best score} | level 0 unlocked, score −1 | arcade levels |
| +0x22C | f32 | 0.5 | ? |
| +0x230/+0x231 | u8 | 1 / 1 | ? |
| +0x234..+0x250 | see 4.5 | 3, 1, 1, 0, 0, 1, 0, 0.5 | graphics settings |
| +0x254 | u32 | 0x10 | ? |
| +0x272 | wchar[13] | = name | short name |
* Console variables (`FUN_0055cc20`): `InvertMouse`, `cl_bShowFPS` (byte 0x66c3d4), `cl_bShowNetStats` (0x66c3d5), `cl_bAutoReload` (0x615d08), plus `Name`/`Team` and others.
* **Unlock table** (static init `FUN_005da6e0`, 24-byte records at 0x614fc0..0x61570f, checked by `FUN_004af530`). Each record is {mode (0 story, 1 arcade), level, minimum rank, reward kind, reward index, reward-name LTXT}.
  * Story: chapter c (1..11) with rank ≥ 2 unlocks the arcade level for c. Its name is LTXT 0x2DE + 2·level.
  * Arcade: level i with rank ≥ 4 unlocks extras flag N. The rewards:

    | arcade idx | extras flag | name LTXT |
    |---|---|---|
    | 0 | 6 | 0x3DE |
    | 1 | 2 | 0x3DC |
    | 2 | 1 | 0x29E |
    | 3 | 3 | 0x2A1 |
    | 4 | 0 | 0x3DB |
    | 5 | cheat 9 | 0x276 |
    | 6 | 4 | 0x2A2 |
    | 7 | cheat 1 | 0xA7 |
    | 8 | 5 | 0x3DD |
    | 9 | 7 | 0x3DF |
    | 10 | 8 | 0x29F |
    | 11 | 9 | 0x3E0 |

    Unlock message formats: LTXT 0x29B (extras), 0x29C (cheat), 0x29D (level).
* The arcade index → level number table is in `.rdata` 0x5e9fc4 (`FUN_00484770`).

---------------------------------------------------------------------------------------------------

### 6. Starting a game
* Story: choose chapter and difficulty on screen 1. Message 100 then plays 0x7D7, fades out the pages and the music, and `FUN_004849f0` loads the level (story chapters `envs\sp_00`..`sp_11` by `DAT_0061410c`).
* While loading, the screen shows `ch<N>.dds` with the chapter name 0x30E + 2N and description 0x30F + 2N.
* Chapter music is chosen by chapter from a local table in `FUN_00484ba0` (`FUN_004271e0(track, loop = 1, fade = 0.5)`).
* After a level: 0x6C continues to the next unlocked chapter. Chapter 0xC is the end, which leads to credits.

### 7. Multiplayer game setup (`FUN_00495ee0`; page DAT_00678eb0, title 0x4E)
* The value callback for every row is `LAB_00495890` (cycle) or `FUN_004957f0` (toggle), with the action arg = the setting index.
* Header rows, in order:
  * "Select/Start" **0x5C** (→ screen 1), or **Back 0x5D** (kind 6).
  * **0x470** (`FUN_00495d30`, opens message box 0x17).
  * When hosting: **0x1EA** (disconnect, confirm `FUN_0049a220`).
  * **Game type 0x58**: cycle 0..11 over the mode names below.
  * **Map 0x26F**: cycle 0..maps−1.
  * **0x407**: cycle 0..0x20 (max players).
  * Host only: **0x40C** text entry, 13 chars (server name), and **0x417** text entry, 13 chars (password).
* Rules per game type (LTXT id / type / storage / max). `[c]` marks a row shown only when extras flag 6 is unlocked.

| mode | rows |
|---|---|
| 0 | 0x5E cyc max30, 0x61 cyc 100, 0x473 cyc 100, 0x63 tog, 0x400 tog, [c]0x3DE tog, 0x64 tog, 0x469 tog, 0x246 tog, 0x476 cyc 24, 0x29A cyc, 0x67 cyc, 0x299 cyc 12 |
| 1 | 0x5E, 0x61, 0x473, 0x18A tog, 0x400, [c]0x3DE, 0x66 tog, 0x63, 0x64, 0x469, 0x476, 0x29A, 0x67, 0x299 |
| 2 | 0xA0 cyc 30, 0x63, 0x18B tog, 0x400, 0x480 cyc 30, [c]0x3DE, 0x64, 0x469, 0x476, 0x299 |
| 3 | 0xA0, 0xA1 tog, 0x63, 0x18A, 0x400, 0x480, [c]0x3DE, 0x18B, 0x66, 0x64, 0x469, 0x476, 0x299 |
| 4 | 0x5E, 0x61, 0x473, 0x18B, 0x400, [c]0x3DE, 0x64, 0x469, 0x476, 0x29A, 0x67, 0x299 |
| 5 | 0x5E, 0x61, 0x473, 0x18A, 0x400, [c]0x3DE, 0x66, 0x64, 0x246, 0x469, 0x476, 0x29A, 0x67, 0x299 |
| 6 | 0x5E, 0x61, 0x473, 0x189 tog, 0x400, [c]0x3DE, 0x64, 0x469, 0x476, 0x29A, 0x67, 0x47B cyc 3, (team count, max = players−1) |
| 7 | 0x5E, 0x61, 0x473, 0x189, 0x400, 0x469, 0x476, [c]0x3DE, 0x47C cyc 3 |
| 8 | 0x5E, 0x61, 0x473, 0x66, [c]0x3DE, 0x400, 0x18A, 0x1B7 tog, 0x469 |
| 9 | 0x5E, 0x61, 0x473, 0x266 cyc 60, 0x66, 0x18A, 0x189, 0x400, 0x476, 0x469, [c]… |
| 10 | 0x66, 0x18A, 0x189, 0x400, 0x469, 0x476, [c]0x3DE (disabled), 0x5E, 0x1D5 cyc 250, 0x473, 0x47A cyc 100 |
| 11 / default | (see the Ghidra source after line ~120200; includes 0x2B9 cyc 2) |

* Game-mode names (`FUN_00553430`, index → LTXT): 0 0x71, 1 0x72, 2 0x9C, 3 0x9D, 4 0x9E, 5 0x19D, 6 0x19B, 7 0x19C, 8 0x73, 9 0x74, 10 0x199, 11 0x19A. Unknown = 0xCB.
  These correspond to the known names Deathmatch, Team Deathmatch, Elimination, Team Elimination, Vampire, Judges vs Perps, Runner, Bounty Hunted, Blockwar, Umpty Raid, Informant, Thief, **but the order is not confirmed**.
* Game-mode descriptions (`FUN_00553520`): 0x2CD, 0x2CE, 0x2CF, 0x2D0, 0x2D1, 0x2D5, 0x2D8, 0x2D6, 0x2D3, 0x2D2, 0x2D7, 0x2D4.

### 8. Music / ambience
* No explicit front-end music start was found in the decompiled code apart from the credits (track 0x1F). The menu music is probably started by the `sp_menu` level's script or sound data (an `SMSG`/`esfx` chunk), or by an undecompiled label.
* UI ambience: loop 0x7D4 (see 1.6).

### 9. What to extract next (to complete the item labels)
Read these from Dredd.exe. File offset = VA − 0x400000, valid for `.text` and `.data` because raw == va.
1. **Static item tables**, 0x2C-byte records, layout in 1.4. Read +0x18 as the label id, +0x1C type, +0x24 max, +0x28 flags, +0 kind, +8 arg.
   * 0x614838 ×5 (main menu)
   * 0x614938 ×4 (screen 2)
   * 0x614e38 ×3 (screen 7)
   * 0x614a08 ×7 (options)
   * 0x6145d8 ×7 (controls)
   * 0x6141b8 ×24 (key bindings)
   * 0x614b40 ×2 (Yes/No)
   * 0x617990 ×5 (graphics)
   * 0x614f1c, 0x614ef0 (Accept/Cancel rows)
   * 0x613eb4, 0x614f48, 0x614758 (16-byte default cancel messages)
   * `DAT_00614798[3]` (difficulty label ids)
   * 0x614ecc/0x614ed0 (on/off texture name pointers)

   Function-pointer fields that point into `.text` can be left as addresses.
2. **`.rdata`** (0x5E4000–0x60F63C, raw == va):
   * splash table 0x5ECBF0 (3 × 16 bytes, name pointers)
   * rank-name ids 0x5ECB8C
   * options choice ids 0x5ED078
   * layout constants 0x5ed9xx / 0x5e4750 / 0x5ed978 (item size, row spacing)
   * blink and scan-line timings 0x5ecd70, 0x5ed9dc, 0x5ed9e0
   * key-config defaults for the menu input device (pointer at device+(−8); default keys in `FUN_005667b0`'s config argument)
3. **Undecompiled labels** to define as functions in Ghidra, then re-export:
   * 0x492de0, 0x492d10, 0x569a90 (options rows)
   * 0x4896f0, 0x4896e0, 0x489600, 0x489b40, 0x489590 (controls/bindings)
   * 0x48f2d0, 0x48f340, 0x48f3b0, 0x48f5c0 (level select)
   * 0x4946f0, 0x494e10, 0x4941e0 (profiles)
   * 0x49b860 (save slots)
   * 0x495890, 0x495860, 0x4953f0 (MP rules)
   * 0x48a300 (keyboard)
   * 0x5d84e0-style static initialisers between 0x493420 and 0x493b60 (the builder of table 0x676310 for screen 0x11)
   * the constructors of screens 0x12, 0x16 and 0x26 (`FUN_00494d30` is a generic list ctor with title 0x280)
4. The LTXT string table (Misc/English.asr) itself, to turn the ids above into text.

## Appendix B: fonts, text, settings and bindings


Source: Ghidra C export of the GOG Dredd.exe. Addresses are function entry points (FUN_xxxxxxxx)
or globals (DAT_xxxxxxxx). Constants that live in .rdata/.data are NOT in the export; where a value
is only visible as `_DAT_005exxxx` it is marked **[const unknown]**.

---------------------------------------------------------------------------------------------------
### 1. Fonts

#### 1.1 Chunk dispatch
Chunk dispatcher FUN_00438xxx (Ghidra line ~43200). After the 4-byte tag it reads the rest of the
header with a size specific to the tag, so a few chunks carry extra header words which our decoder
treats as the start of the payload:

| tag | handler | header bytes after tag | notes |
|---|---|---|---|
| FONT 0x544e4f46 | FUN_00436570 | 12 (size, version, unk) | payload starts right after the 16-byte header |
| HTXT 0x54585448 | FUN_00436ae0 | 16 (… + count) | |
| LTXT 0x5458544c | FUN_00438dd0 | 16 (… + count) | known |
| PTXT 0x54585450 | FUN_00438e90 | 20 (… + groupKey + count) | |
| TTXT 0x54585454 | FUN_0043a580 | 16 (… + count) | |
| TEXT 0x54584554 | FUN_0043a430 | 16 (… + count) | texture-name table |
| TXTM 0x5458544d | same no-op label as MSHV etc. | — | skipped |

#### 1.2 FONT v2 payload (confirmed size; matches our decoder)
`char name[100]; f32 lineHeight; u32 pageCount; pageCount × page{ char texture[100]; u32 runtimeTexHandle(ignored, 4 bytes, i.e. texture is effectively char[104..108]); u16 firstChar; u16 lastChar; u32 texW; u32 texH; } then (last-first+1) × glyph{f32 u, f32 v, f32 width}`.
In memory the page record is 0x78 bytes: +0x00 name[100], +0x64 texture handle (filled by
FUN_004069e0(name, currentContext)), +0x68 glyph array ptr, +0x6c first, +0x6e last, +0x70 texW,
+0x74 texH. The loader (v2 branch) reads 0x78 raw bytes per page and then overwrites +0x64/+0x68,
so `texture` = bytes 0..0x63 of the page (the next 4 are junk). Texture name is used as-is
(already "\fonts\..._0.tga"); it is resolved through the normal texture registry, i.e. the
texture in the same .asr's RSCF.
Font object (0x78 bytes, FUN_00417f20 ctor): +0x04 lineHeight (f32), +0x08 pages ptr, +0x0c
pageCount, +0x10 copy of name (registry key), +0x74 byte "skip drawing spaces" (set only by the v1
loader).
v1 (old) layout, FUN_00436570 v==1 branch, for completeness: f32 lineHeight; u16 first; u16 count;
f32 texW; f32 texH (rounded to int); char texname[255] (prefixed "\fonts\"); u8 pad; then
0xbf4/12 = 255 glyphs. Not used by the retail fonts.

#### 1.3 Registry / selection
* FUN_00417e70 creates DAT_006212d0 = 16 font slots + a name hash table DAT_006212d4; also calls
  FUN_00561d00 (icon-glyph table init, see 1.8).
* FUN_004182e0 registers a loaded font by name (+0x10); a duplicate name just bumps a refcount.
* FUN_00418420(name) → slot id. FUN_00417ef0(id) selects (DAT_006212d8; -1/empty → slot 0).
* FUN_00491450 (frontend load): loads graphics\frontend\menus.asr, fonts\Dreddf24.asr,
  fonts\Dredds32.asr; DAT_00671b08 = id("Dredd1_24_Outline.asr") (menu font, used ~15×),
  DAT_00671b0c = id("Dredd1_28.asr") (4×); sets DAT_00673a88 = 1.36f (icon aspect, 1.8).
* FUN_00419150 frees all fonts.

#### 1.4 Units — how a glyph quad is built (FUN_00418020)
Inputs: pen (x,y) in **pixels**, glyph {u,v,w}, page {texW,texH,tex}, font lineHeight H, scale s.
* x0 = penX, x1 = penX + s·w
* y0 = penY, y1 = penY + K·H·s, K = _DAT_005e8464 **[const unknown; almost certainly 1.0]**
* u0 = u, u1 = u + w/texW
* v0 = v, v1 = v + H/texH
So u,v are normalised top-left corners; `width` and `lineHeight` are in texels of the *nominal*
texW×texH (512×512 in both fonts even though the DDS is 256×256 — harmless because only the ratio
is used). Every glyph cell is a full line tall (no per-glyph y offset or height).
* Culling: dropped if x0 ≥ clip.right or y0 ≥ clip.bottom or x1 ≤ clip.left or y1 ≤ clip.top.
* Clipping: each edge clamped to the clip rect with linear UV interpolation.
* Emitted as one screen-space textured quad, vertex colour = ARGB arg (submitted via FUN_00472fc0).
* Clip rect default (no rect passed) = {0,0,screenW,screenH}; DAT_006238c8 = screen **width**,
  DAT_006238c4 = screen **height** (confirmed by FUN_00472f50 setRes(w,h) and FUN_0056d4f0).

#### 1.5 Advance / spacing / measuring
* advance(ch) = s·w(ch) + spacing(s), spacing(s) = round( w('A')·s·S1·C + S0 ) — FUN_00418480.
  S1 = DAT_006212f0, S0 = DAT_006212ec, C = _DAT_005e47a0: all static data, no writer in the code
  → **[const unknown]**. Use 0 extra spacing unless visual comparison says otherwise (the result is
  integer-rounded pixels, so it is at most a pixel or two).
* Line height (FUN_004182b0) = K·H (unscaled); drawn line pitch = K·H·s·lineSpacing.
* FUN_00418610(wstr, s, maxChars) / FUN_00418520(cstr, s, maxChars): sum of advances up to NUL or
  '\n' (maxChars −1 = unlimited). Missing glyph → width 0 but spacing still added (in drawing a
  missing glyph adds nothing — small inconsistency, reproduce if exact layout matters).
* FUN_00417fe0(ch, s) = s·w(ch) without spacing.

#### 1.6 Character lookup (FUN_00417f30)
1. Icon-glyph table first (1.8). 2. If flag 0x200 and 'a'..'z' → uppercase. 3. Linear scan of
pages for first ≤ ch ≤ last. 4. Not found → glyph is skipped (no quad, no advance). Character 0
never matches. So any UTF-16 char outside 32..255 (e.g. Cyrillic for the Russian build unless a
second page exists) silently disappears. Narrow-string variants widen bytes by sign-extension
(chars ≥0x80 in char* text become 0xFFxx and vanish — only matters for debug text).

#### 1.7 Drawing (core = FUN_00418930)
`draw(wstr, clipRect*, x, y, lineSpacing, scale, argb, flags)` returns "anything drawn".
Wrappers: FUN_004191f0(x,y,argb,flags,fmt,…) → lineSpacing 1, scale 1, no rect, wide printf
into 256 chars. FUN_00419280(x,y,scale,argb,flags,fmt,…). FUN_004193e0 = same with narrow fmt.
FUN_004194a0(rect,x,y,lineSpacing,scale,argb,flags,fmt,…) forces flag 0x100. FUN_00419570 narrow.
Formatting: FUN_00406310 (wide vsnprintf, %ls/%d/%s etc.), 255 chars max.

Flags (4th arg of FUN_004191f0):
| bit | meaning |
|---|---|
| 0x001 | coordinates (x,y and rect) are normalised 0..1 → ×screenW / ×screenH. Output pen position is converted back. |
| 0x004 | horizontal centre: x −= 0.5·lineWidth (with 0x100: x = rect.l + (rectW−lineW)/2). Per line. |
| 0x008 | right align: x −= lineWidth (with 0x100: x = rect.l + rectW − lineW). |
| 0x010 | apply viewport transform (PTR_DAT_00613d08+0x3c: scaleX, scaleY, offX, offY) — split-screen/safe-area. |
| 0x020 | bottom align: y −= totalHeight (with 0x100: y = rect.t + rectH − totalH). |
| 0x040 | vertical centre: y −= 0.5·totalHeight (with 0x100: y += 0.5·(rectH−totalH)). |
| 0x080 | word-wrap to rect width (FUN_00418700). |
| 0x100 | x,y are relative to rect top-left (x ignored, i.e. 0, when wrapping). |
| 0x200 | force upper-case a–z. |
| 0x400 | measure only (layout runs, nothing submitted). |
No outline/shadow bit exists: the "Outline" font has the outline baked into the texture.
Common combos: 1 (left, normalised), 5 (centred), 9 (right), 0x49 (right+vcentre), 0xc5
(centre+vcentre+wrap — dialog boxes).
Layout: totalHeight = lineCount·K·H·s·lineSpacing (first line K·H·s); lines split on '\n'.
Word wrap: break after the last space or '-' that fits; if none, break mid-word and draw an extra
'-' glyph at the end of that line.
Outputs: DAT_006212e8 = pen x after the last glyph, DAT_006212e4 = y after the last line
(normalised if flag 1) — used to chain text.
Per-string scale escape: a string beginning U+E000 <≤9 ASCII chars> U+E000 has the chars parsed as
a float (FUN_00404b80) that multiplies `scale`.
Typical call-site scales: `scale = screenW × _DAT_005e456c` **[const unknown; likely 1/640 or
1/800]** — i.e. menu text scales with resolution. Debug text uses scale 1.0. Menu colours seen:
0xff4dc7ff (blue labels, same as HUD default), 0xffffffff (values), 0xfff1fd35 (key names in the
controls screen, FUN_004897a0, drawn at x=0.887 with flags 0x49, auto-shrunk to fit a max width).

#### 1.8 Inline icon glyphs (FUN_00561d00/FUN_00561d80/FUN_00561de0)
Static table at DAT_00685f28, DAT_005f7ca0 entries of 16 bytes {u16 char; u32 spriteIndex; char*
spriteName; u8 useTextColour}. Chars (presumably private-use U+E0xx) map to TTXT sprites (1.9).
Advance = (u1−u0)·sprite.sx·s; drawn with height (v1−v0)·sprite.sy·s·1.36, vertically centred on
the text line; tinted with the text colour only if useTextColour else white. The table contents are
static data **[unknown]** — likely controller/mouse button icons.

---------------------------------------------------------------------------------------------------
### 2. Other text chunks

* **LTXT** (FUN_00438dd0): known — string table by index (FUN_00403680(id)).
* **PTXT** (FUN_00438e90, versions ≤5): header words groupKey (u32, hash) and count. If version ≥5
  a u32 language id follows and the chunk is ignored unless it equals the current language
  (DAT_0061d054, set by FUN_00403a90). If version ≥4 a padded name string follows (ignored).
  Then count × {u32 nChars incl NUL; UTF-16LE}. Stored as group[groupKey][i] (hash table of 61
  buckets, FUN_004038a0). "Paged/grouped text" — e.g. per-level/cut-scene text lists.
* **HTXT** (FUN_00436ae0): count × {u32 key; u32 nChars; UTF-16LE}; stored in a hash map key→string
  (FUN_00403480 allocate, FUN_00403360 insert). Strings looked up by hashed name.
* **TTXT** (FUN_0043a580): sprite-atlas definitions. Payload: padded string textureName; then count
  × {f32 u0, v0, u1, v1, sx, sy; padded string spriteName}. Each sprite is registered (FUN_00407920)
  in a 150-entry table (DAT_0061d988, 0x34 bytes: texture name, texture handle, u0 v0 u1 v1 sx sy,
  name hash, context, used) under hash(spriteName). Hash (used everywhere for names): lower-case
  A–Z, '\\'→'/', h = h·31 + c (signed char). sx,sy are the pixel size factors: on-screen size =
  (u1−u0)·sx by (v1−v0)·sy. Used by the HUD (graphics\HUD\hud.asr, hud2.asr), menus
  (menus.asr) and icon glyphs.
* **TEXT** (FUN_0043a430): count × padded string → texture-name table (index → handle).
* "Padded string" = NUL-terminated, read in 4-byte units (total length rounded up to 4), ≤512
  (FUN_00458700).

---------------------------------------------------------------------------------------------------
### 3. Settings persistence

#### 3.1 Registry — only one value
FUN_00565060: HKLM\Software\Rebellion\Dredd, value **"Language"** REG_DWORD. Missing → created
with 0. Accepted values 0,1,3,4 (anything else, including 2 and 5, → 0). FUN_00492d50(lang) loads:
0 misc\english.asr + misc\cstext\cs_en.asr, 1 french/cs_fr, 2 german/cs_ge, 3 italian/cs_it,
4 spanish/cs_sp, 5 russian/cs_ru (the last two only reachable by code, not registry).
Language 1 (French) also selects the AZERTY default key table (3.3).
No other registry values, no .ini/.cfg (NetworkGfx.cfg is MP-only). Everything else lives in the
**profile file**.

#### 3.2 Profile files (FUN_005694a0 enumerate, FUN_00569670 load, FUN_00569710 save)
* Files `save<N>.dsg` (N = 0..9, first free) in the working directory; max 10 profiles.
  The checkpoint saves of a profile live in a sub-folder named after the file stem:
  `save<N>\save<k>.dsg` (FUN_00569980). Deleting a profile deletes the folder's *.dsg
  (FUN_005693d0).
* Size 0x290 (656) bytes, raw struct dump, u32 version 0x2A first. Version 0x29 files (0x26C bytes)
  are upgraded by FUN_004af750; anything else is deleted on enumeration.
* Enumeration caches the name (64 bytes at +0x130) per file. At boot (FUN_00564e?? near line
  264370) every profile is loaded and the one with +0x28C set (last used) becomes current, else the
  first, else a new default.
* Defaults: FUN_004af280(languageOrName, unlockAll) / FUN_004af950. Apply: FUN_004af490 (audio,
  HUD alpha, then FUN_0056d4f0 video).

Profile layout (current profile pointer DAT_0061415c; per-player array DAT_0061415c[4]):
| off | type | default | meaning (confidence) |
|---|---|---|---|
| 0x000 | u32 | 0x2A | version |
| 0x004 | u8 | 0 | **subtitles** (speech text shown only when set: FUN_00…170471, 263082) — high |
| 0x005 | u8 | 1 | dirty flag (save needed) |
| 0x008 | u32[29] | table | **key bindings** (3.3) |
| 0x07C | u8 | 0 | **invert mouse Y** (toggled by console cmd InvertMouse) — high |
| 0x07D | u8 | 0 | auto-centre view when moving (look-spring; FUN_004abb30) — medium |
| 0x07E | u8 | 0 | crouch is toggle (else hold) — medium |
| 0x080 | f32 | 1.0 | **mouse sensitivity vertical** (pitch) — high |
| 0x084 | f32 | 1.0 | **mouse sensitivity horizontal** (yaw) — high |
| 0x088 | u32 | 800 | **screen width** |
| 0x08C | u32 | 600 | **screen height** |
| 0x090 | f32 | 1.0 | volume channel 1 (Bink-streamed audio = **music**) — medium |
| 0x094 | f32 | 1.0 | volume channel 0 (global DirectSound attenuation = **SFX/speech**; 0 → −10000 mB) — medium |
| 0x098 | u32 | 0 | speaker/sound mode (DAT_0063476c; value 1 disables 3-D panning ⇒ mono?) — low |
| 0x09C | f32 | 1.0 | unknown (not seen read) |
| 0x0A0 | i32[12][3] | −1 | best score per level × difficulty (story mode) |
| 0x130 | wchar[32] | "Judge Dredd" | profile name |
| 0x170 | u8[64] | 0 (some 1) | unlocks (bytes 0x170,0x172,0x173,0x17A,0x19E,0x19F,0x1A2 pre-set) |
| 0x1B0 | u32 | 0 | MP character/skin id |
| 0x1B4 | u32 | 12 | unknown (MP) |
| 0x1B8 | u32 | 0 | unknown |
| 0x1BC | u8[13] | 0 | unlocked extras |
| 0x1CC | 12×{u8 unlocked; f32 best=-1} | | arcade-mode level unlock + best |
| 0x22C | f32 | 0.5 | **head-bob / view sway amount** (FUN_004bc0xx) — medium |
| 0x230 | u8 | 1 | hardware-sound/EAX flag (DAT_00614121) — low |
| 0x231 | u8 | 1 | unknown |
| 0x234 | u32 | 3 | **texture detail** 0..3 (mip bias: drop 8/9/10/none levels; names str 0x432,0x3F9,0x433,0x3FA) |
| 0x238 | u32 | 1 | unknown video toggle |
| 0x23C | u32 | 1 | **trilinear filtering** (mip filter linear vs point; names 0x3FB off/0x3FC on) |
| 0x240 | u32 | 0 | **anisotropy** level (≤ device max DAT_00655144; <2 = bilinear) |
| 0x244 | u8 | 0 | unknown video toggle |
| 0x248 | u32 | 1 | unknown video toggle |
| 0x24C | u32 | 0 | **anti-alias** 0..4 → none,2×,4×,6×,8× multisample (str 0x3F7,0x434..0x437; options only offered if CheckDeviceMultiSampleType succeeds, FUN_004721f0) |
| 0x250 | f32 | 0.5 | a 0..1 slider shown as "%.0f%%" — most likely **brightness/gamma** (FUN_004720b0 builds a gamma ramp, D3D8 SetGammaRamp; formula hidden in x87) — medium |
| 0x254 | u32 | 16 | MP setting (e.g. max players/score limit) |
| 0x258 | u16+… | 0 | unknown |
| 0x272 | wchar[13] | name | short name (MP) |
| 0x28C | u8 | 0 | last-used profile marker |
Video apply (FUN_0056d4f0): AA change or resolution change → FUN_00472f50(w,h) device reset.
Renderer is Direct3D 8, fullscreen (CheckDeviceMultiSampleType windowed=FALSE, X8R8G8B8 + D24S8).
No windowed option and no explicit colour-depth option were found (always 32-bit X8R8G8B8).
Boot resolution is 640×480 before the profile is applied (FUN_00564xxx: setRes(0x280,0x1E0)).
Resolution list: the options screen shows "%i x %i" (FUN_00492f20) — the list itself comes from
D3D mode enumeration (code not in readable form). Video options screen = menu id 0x25 with 5
items (FUN_00565c00, title str 0x3FF; init FUN_00565a10, labels FUN_005658b0).

#### 3.3 Key bindings
29 u32 slots at profile+0x08 (also mirrored for the controls menu at DAT_0066c708…0x66c778,
FUN_00489360(slot)). Defaults copied from one of three 0x74-byte static tables
(FUN_00565510(_, preset 0..2): DAT_005f7740 + preset·0x74, or DAT_005f7828 + preset·0x74 when
language==1/French) — **contents are static data, not in the export**.
Slots 0–3 hold *axis ids* (index into the analog array DAT_0061fd28, where [1] = mouse Y delta,
[2] = mouse X delta), slots 4+ hold key codes (this is why real save files show ASCII from 0x18).

| slot | off | use | evidence |
|---|---|---|---|
| 0 | 0x08 | look up/down axis (pitch ×sens 0x80, invert 0x7C) | FUN_004ad5a0 |
| 1 | 0x0C | look left/right axis (yaw ×sens 0x84) | FUN_004ad5a0 |
| 2 | 0x10 | move forward/back axis | free-cam FUN_00487xxx l.108821 |
| 3 | 0x14 | strafe axis | same; FUN_004abb30 |
| 4 | 0x18 | fire (held) | FUN_004f01e0 |
| 5 | 0x1C | weapon action A (held, sets weapon+0x62) | FUN_004f0660 |
| 6 | 0x20 | weapon action B (held, weapon+0x61) | FUN_004f0600 |
| 7 | 0x24 | reload (edge) | FUN_004f0390 |
| 8 | 0x28 | previous weapon | FUN_004f0540 |
| 9 | 0x2C | next weapon | FUN_004f0480 |
| 10 | 0x30 | cycle ammo / weapon mode (Lawgiver) ; also "run" in free-cam | FUN_004f0840 |
| 11 | 0x34 | forward | l.108827 |
| 12 | 0x38 | backward | |
| 13 | 0x3C | strafe left | |
| 14 | 0x40 | strafe right | |
| 15 | 0x44 | unknown | |
| 16 | 0x48 | crouch (hold/toggle by 0x7E; blocked when no head-room) | FUN_004ad5a0 |
| 17 | 0x4C | shout/arrest (plays random speech 0xBBA…) | FUN_004ad5a0, l.135897 |
| 18 | 0x50 | jump / respawn | FUN_004ad5a0 |
| 19 | 0x54 | use / interact (single-player only) | FUN_0051eb90 |
| 20 | 0x58 | zoom/scope (held) | |
| 21 | 0x5C | action (edge, flag 0x80) — melee? | |
| 22 | 0x60 | in-game menu / pause | l.110046 |
| 23 | 0x64 | MP/menu related | l.110053 |
| 24–26 | 0x68–0x70 | show overlay 0/1/2 (objectives / MP scores) FUN_00563ce0 | |
| 27 | 0x74 | send message 0x8029 (drop weapon / taunt?) | |
| 28 | 0x78 | console toggle | FUN_0055bd20, FUN_0045a600 |
Gameplay names marked "?"/medium are inferred from behaviour; the controls menu shows 11–12
rows per page (FUN_004897a0, screen 0xF, 7 items; full list screen 0x10, 24 items).

**Engine key codes** (state arrays DAT_0061fb08 cur / DAT_0061f8f0 prev, 0x215 entries;
FUN_00458ad0 = down, FUN_00408010 = pressed this frame, FUN_004aeed0 = released):
* printable keys: their ASCII code (lower-case letters, digits, space 0x20, Enter 0x0D,
  Backspace 0x08, Tab 0x09, Esc 0x1B);
* other keys: Windows VK code + 0x100 (Shift 0x110, Ctrl 0x111, Alt 0x112, Pause 0x113, Caps 0x114,
  PgUp..Down 0x121–0x128, Ins 0x12D, Del 0x12E, Win 0x15B/0x15C, Apps 0x15D, Numpad0–9
  0x160–0x169, Num* 0x16A, Num+ 0x16B, Num− 0x16D, Num. 0x16E, Num/ 0x16F, F1–F16 0x170–0x17F,
  NumLock 0x190, Scroll 0x191, LShift 0x1A0, RShift 0x1A1, LCtrl 0x1A2, RCtrl 0x1A3, LAlt 0x1A4,
  RAlt 0x1A5);
* mouse (DirectInput 8, buffered; FUN_0047d530): buttons 0–3 → 0x1A9–0x1AC (0x1AD a 5th), wheel up
  0x1AE, wheel down 0x1AF; mouse deltas → analog axes 1 (Y) and 2 (X) (FUN_0047d8d0).
* 0x1B1–0x1C0: joystick buttons (one generic name string 299).
* 0 = unbound (name string 300).
Key display names: FUN_00566b40(code, out) → string-table ids (0x118 Backspace, 0x119 Tab, 0x11A
Enter, 0x11B Esc, 0x11C Space, 0x11D Shift, 0x11E Ctrl, 0x11F Alt, 0x464 Pause, 0x356 Caps,
0x120–0x127 PgUp/PgDn/End/Home/Left/Up/Right/Down, 0x128 Ins, 0x129 Del, 0x28B numpad digit,
0x286–0x28A numpad ops, 0x3ED F-key, 0x3EE/0x3EF Scroll/NumLock, 0x3E7–0x3EC L/R Shift/Ctrl/Alt,
0x12A mouse button, 0x357/0x358 wheel down/up, 299 joystick, 300 none).
Rebindable test FUN_00566eb0: rejects Tab, Esc, 0x10C, Ctrl, Alt, Win keys, Apps; accepts 1..0x1AF.

#### 3.4 Difficulty
Not a stored option: selected per game start; current index DAT_00614124 (0..2) combined with
level DAT_0061410c to index the score table at +0xA0. Game mode DAT_00614114: 0 story, 1
multiplayer, 2 arcade.

---------------------------------------------------------------------------------------------------
### 4. Console variables / commands
Registration:
* Commands (FUN_00459460, linked list DAT_00642760 sorted case-insensitively; record {name, argType,
  fn, flags, flags2, next}). Wrappers by argument type: FUN_00459640 type 0 (no arg),
  FUN_00459670 type 1 (bool/int arg), FUN_004596d0 type 3, FUN_00459760 type 6 (string arg).
* Variables (FUN_00459530, sorted array DAT_00640f28, max 128, 28-byte records {name, type, flags,
  ptr, a, b, c}): FUN_00459790 bool, FUN_004597c0 int(min,max), FUN_00459800 float(min,max),
  FUN_00459840 string(maxLen). Printing "%s: %i" / "%.6f" / "%s"; set errors "Parameter cannot be
  negative", "Invalid parameter".
* Built-ins (FUN_0045axxx l.73007): Clear, Help, ?, ListCmds, ListVars, Quit.
Non-multiplayer entries:
| name | kind | storage | default |
|---|---|---|---|
| cl_bShowFPS | bool var | DAT_0066c3d4 | static (likely 0) |
| cl_bShowNetStats | bool var | DAT_0066c3d5 | static (likely 0) |
| cl_bAutoReload | bool var | DAT_00615d08 | static [unknown] |
| hudcolour | int var | DAT_0067ddf0 | 0x004DC7FF (RGB, set in FUN_00…168408) |
| hudalpha | int var | DAT_0067ddfc | set from profile on apply |
| con_szRemoteCmdPassword | string(16) | DAT_006427a8 | "" |
| InvertMouse | cmd(bool) | FUN_0055c5e0 → profile+0x7C | |
| KillSelf, Name, Team, TeamTalk, VotePlayer, VoteMap, Talk, Tell, TimeLeft, ListMaps, ListPlayers, RemovePlayer, RotateMap, PrintFPS, Version, RemoteCmd | commands | | |
MP vars (not listed): mp_* (MultiplayerGameType, mp_iTimeLimit…, mp_fCreditPoolMultiplier,
mp_bFlagTimeLimit…, mp_bMirrorWorld, mp_bRemoveEmptyWeapons).
Console toggle key = binding slot 28.

---------------------------------------------------------------------------------------------------
### 5. Menu screens (for the front-end work)
Constructor FUN_0049dd70(this, screenId, itemTable, itemCount, titleStringId, …, style). Item
tables are static data (not in the export).
| ctor | screen id | items | title str | likely screen |
|---|---|---|---|---|
| FUN_004927f0 | 0 | 5 | 0x253 | main menu |
| FUN_00491ea0 | 2 | 4 | 0x209 | |
| FUN_00499c70 | 7 | 3 | 0x298 | |
| FUN_00493bc0 | 0xD | 7 | 0x352 | options |
| FUN_00489c20 | 0xE | — | — | |
| FUN_00489990 | 0xF | 7 | 0x2B7 | controls |
| FUN_004899c0 | 0x10 | 24 | 0x33C | key bindings list |
| FUN_00493b60 | 0x11 | var | 0x34B | profile list |
| FUN_00493b90 | 0x1A | 2 | 0x294 | yes/no |
| FUN_0048c2b0 | 0x1B | — | 0x20D | |
| FUN_0048c280 | 0x1C | — | 0x33E | |
| FUN_0048def0 | 0x1E | — | 0x273 | |
| FUN_0049bc90 | 0x23 | — | 0x35E | |
| FUN_00565c00 | 0x25 | 5 | 0x3FF | video options |
Options summary strings (FUN_00492f20): two "%.0f%%" (volumes), a mode name from table
DAT_005ed078[DAT_00674e2c] (sound mode), a value, "%i x %i" (resolution), two "%.0f%%"
(mouse sensitivities). Controls screen also formats two "%.0f%%" (FUN_00489640).
