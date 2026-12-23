# What remains for a 1:1 match

This is the working list of everything that still differs from the original
game. Each item says what we have now, what the original does (as far as it
is known), and what is needed to close the gap. "Ours" marks provisional
behaviour we wrote ourselves because the original is not traced yet.

Status: **done**, **partial** (works, not yet matched to the original),
**missing** (not started), **blocked** (waiting on a report from real data).

## World and level

| Item | Status | Now | Needed |
|---|---|---|---|
| Level geometry, materials, sky | done | Drawn from EMOD/TEXT/MTRL/SKYB, y-down data mirrored to y-up (left and right as in the original) | Lighting (LITE) and lightmaps |
| Level collision | done | Static triangles; doors push bodies out of their boxes, lifts hold what stands on them (ours) | Lift walls; moving the movers' own collision as the original |
| Lifts (ENTI 0x15) | partial | The path follower's record, messages 3/4/5/0xD, motion at its speed, sent back when blocked for a second (docs/SCRIPTING.md 5a); carries the player and characters (ours); its three sound ids (SP_00: 506, 507, 508) play as it sets off, looped on one voice while it runs (stopped on arrival), and as it stops (ours: inferred; the running sound used to be restarted every second, which the play-test heard as a repeat) | Where the original plays the three sounds (the path follower 0x450910 stores them, 0x450BC0 plays none); lift walls |
| Doors (ENTI 0x13) | partial | The original's record, messages 3/4/0xB/0xC, linked movers, linear travel, held open by characters, events 5-8; drawn (report dc715c23); solid (ours: box push-out); opened with Action through the original's 2.0-unit use ray | Portals; loop sounds; which doors are usable (object flags); doors placed after SP_00's lift buttons went undrawn while still solid until this round: loading the characters freed the buttons' cached models, and the buttons' posing then wrote over the doors' vertices (fixed; found by the frame log's door lines, which now also test each door against the depth buffer) |
| Trigger volumes (ENTI 0x14) | partial | Decoded (box, who, lists); entering sends list C, leaving list E (inferred); tested against the player and characters (docs/SCRIPTING.md) | Check in play; volumes that move or follow an object |
| Cutscene tracks (CUTS, CTTR, CTAC, CTEV, CTAT) | partial | Decoded as the original's readers take them; played (tracks, clock, loop, events 0/2/3/4), model actors (skinned, and multi-part props bone by bone) drawn while playing, beams (event 9), the menu's 5 s camera cycle (0x490E87), camera field of view, triggers at level start and by message 3/5 (inferred), the menu backdrop's camera; in levels the camera takes over (player held, HUD hidden), letterbox bars, the Bink speech track, skipping after 2 s (docs/CUTSCENES.md) | The letterbox's cinematic aspect (0x613E9C) and FOV correction; attachments; layered clips |
| Stored messages (SMSG) | partial | Loaded in game since report 622456b4's log showed none were (the resource index skipped SMSG); two stores, list sending, immediate delivery as the original; logic entities run: timers, relays, counters, volumes, ambient switches, music cues (docs/SCRIPTING.md) | Objectives message 4 (unknown); character orders other than speech and routes; cutscene events 1000-1002 (CTEV) |
| Props (type 7) | partial | Drawn and solid; 0x8007 (destroyed) and 2 (removed) take one away, as the script does to SP_00's helmet (docs/SCRIPTING.md 7b). Props on a mesh with a FRAG set take shots and break: their replacement model and thrown pieces (7c) | The prop's own death method and damage message (0x8021 / 0x803A); whether props without a FRAG set take damage; the pieces' physics and lifetime |
| Picking up guns | partial | Walking onto a gun takes it when a slot is free, as the original's item-touch handler (0x4C5010) reads; its rounds for a gun already carried, and a swap with both slots full, wait for Action (the game's prompts "Press action to get ammo" 0x360 and "Press action to swap weapon" 0x26A). Touching is ours: the original's in-reach test (0x802C: nearer than 1.25 across the floor, -0.1..2.5 above the feet). Also ours: looking at a gun within 2 m and pressing Action takes it; a dropped gun lands just out of reach ahead, and it, the gun a swap leaves and the guns characters drop are drawn by their world models resting on the surface below (the dropped-item object itself is not traced). The play-test log showed the user never pressed Action at SP_00's table (the tannoy's "go to the firing range" comes from a volume beside it), so the Action-only pickup left them with fists | The item's own touch volume; the swap's prompt and message (0x802A); ammunition caps |
| Moving targets (0x8007) | partial | Decoded with their points; shot, they die as 0x4B1CD0 (event 3, replacement or gone, pieces); 0x800E / 0x800F move and stop them (ours) | The target's message handler; the arrival distance and step words (report) |
| Glass (type 6) | partial | Panes drawn blended with their texture and colour, solid to walk against (layout from the data, docs/FORMATS.md) | Its reader and draw in the export; shatter on hit; the uv floats' meaning |
| Lights (0x11), particles, esfx | partial | esfx decoded in the browser; particle emitters (ENTI 0xA) decoded, run and drawn as the original, turned on and off by messages 3 and 4 (docs/EFFECTS.md) | Lights in play; emitters that follow an object; stretched particles (flag 0x20); blend modes other than 5; named templates (PCLT); the size of the particle array (inferred) |
| Weather (WTHR) | missing | | Decode and draw rain/fog |
| Level culling (MLIN, 0x41A8F0) | partial | MLIN decoded; objects drawn only when the camera's box lists them and their sphere is in view; back faces of the level culled (docs/EXECUTABLE.md, *The level renderer*) | The shape record's own centre and radius; the tree callback 0x419750 (inferred); props' and characters' cull modes |
| Drawing speed | partial | Ours: the level is drawn by our own multithreaded software rasterizer (the original uses Direct3D 8). The pixel loop samples textures in integer maths, draws only each row's covered span, and is optimised even in Debug builds. The log reports frame times every 5 s and the build type | A GPU path |
| Navigation (NAV1) | partial | Decoded from 0x439420 (nodes, links, lists, tree); followers find their way over it (our A*), slide along walls and step off ledges where the way leads down, falling at gravity 10 (ours) | What link words b and c, the u16 lists, node flags and the tree mean; the original's path search and how NPCs cross drops (jump or walk off) |

## Player

| Item | Status | Now | Needed |
|---|---|---|---|
| Movement, jump, crouch | done | Constants from the exe; fixed 60 Hz steps with the jump press latched (game/FixedStep), the view drawn between steps, tested at 17-240 fps | Ladders, ledges, swimming if any |
| Punching | partial | The original's reach (2.5, a ray ahead), no on-screen text | Damage (from data at run time), timing, animation event 0x1C |
| Weapons and slots | partial | Two slots, pick up and swap with action, HUD names from the string table; the level's starting loadout from plrd (0x4ABD80; SP_00 starts unarmed, the other story levels with a Lawgiver); a death gives a Lawgiver back (message 0x8030); each gun's clip from 0x4EEF60's words (Lawgiver 64, shotgun 12, Law Rod 32, ...); SP_00's table guns from its item spawners (ENTI 0x801C) | Weapon stats (damage, rate, spread) from the exe; the plrd words at +0x24 and +0x28; respawning item spawners (ENTI 0x801C) in deathmatch. Picking up now uses the original's reach (1.25 across the floor, 0.1 below to 2.5 above the feet); spawned items rest on the surface below their point (ours) |
| Lawgiver ammo types (4..9) | partial | Names known (0x369..0x36E). Prev / Next ammo type (slots 5, 6: wheel up / down by default) ask the gun to turn (0x4F0660 / 0x4F0600) and 0x4F6390 turns it: type = (type +- 1) mod 6, weapon id 4 + type, one magazine for every type; each type copies four words into the gun (+0x30 from 0x5F2924, +0x34 from 0x615D0C, +0x28 from 0x5F2954, +0x2C from 0x5F296C; the report lists them). The HUD shows 4 + type. From the tables (report): a shot takes 1, 2, 2, 8, 8, 8 rounds by type (0x5F293C, taken by 0x4F68A0; fewer left means a reload) and the shots come 0.105, 0.2, 0.15, 0.6, 0.8, 0.3 s apart (0x5F2924, the gun's +0x30 that its fire timer must pass). Ricochet rounds bounce off the level (ours: a mirror bounce, up to 3, over the rest of the range; the play-test broke SP_00's second target this way) | The switching state and its clip (ours: immediate); +0x34 (80, 80, 80, 80, 0, 0), +0x28 (0.025..0.045) and +0x2C (0.0075..0.0095), likely spread or speed; the sounds 4050..4055 per type; the other types' effects (incendiary, high explosive, heat seeking, armour piercing); per-type damage |
| Grenades | missing | | Throw, bounce, explode |
| Medi-paks, shield | missing | String ids known | Up to 3 medi-paks, auto use at 0 health, shield pickup |
| Lawmeter and arrests | partial | Surrender and arrest states; the perp's own charges and its on-arrest / on-death message lists from its record (FORMATS.md, character tail) | Lawmeter scoring, manacles HUD, penalties for killing |
| Judgement (SJS) | missing | | Original rules |
| Pickups placed in levels | partial | ENTI 8 (0x4B62A0, reader 0x4B6320): rounds, item kind and model; the gun kinds map to weapons (the switch in 0x4B6320), drawn by their multi-part model until taken, then picked up with Action as dropped guns are | Item kinds that are not guns (4, 9, 10, 11, ...); the unidentified 999 word; respawn of pickups; SP_00 has no ENTI 8 at all |

## Characters

| Item | Status | Now | Needed |
|---|---|---|---|
| Placement and models | done | ENTI 0x8001 → NPC template → PCChars model | |
| Skinned animation | partial | Skinning from HSKN + HCAN; clips from the character's slave and master ATBL tables (stand, walk, death, surrender; rows matched by name: ours), in game/ActorClips. Report 34 found why characters did not move: mesh bone values are stored x 3 (shader register offsets, confirmed by the game's skinning shader); the decoder now divides by 3 | Confirm in play and in the report's "character animation" section (skeleton and clips per model, values not a multiple of 3). Then: which cells the original reads per state; aim stances; blending; layered clips (Fettle, shot, reload) |
| Animation tables (ATBL) | partial | All 274 decoded: master and slave tables, stances, row and column names; loaded in play since round 42 (the resource index did not collect ATBL chunks before, so characters fell back to clips by name) | Trace how FUN_0042d830 / FUN_004e0a10 pick cells; the HUD arm tables |
| First-person arms | partial | HUD_DreddRightArm / LeftArm (skinned meshes, with no parts: until this round the loader refused them, so the arms and fists never drew) and the gun model, clips from the "HUD" table as the original picks them (rest, melee = row 7 with fists in column 3, reload; shot row ours), placed and bobbed as 0x4E6EF0 | Confirm placement in play (the log prints the drawn bounds); fidgets, weapon change rows 9/10, arrest, Lawgiver bits; lighting |
| AI | partial | NPCs wait for message 3 (activate) as the original; an order stack per NPC (docs/SCRIPTING.md 6a): say orders pushed by 0x8008/0x8009 run from the top, 0x8005 drops the current order; the level's AI block is read (every order type's data size is known from its reader) and its starting stack used; route orders (11, 28) walk their points; idle, alert, attack, surrender (ours) | What most order types do (only say, route and follower (0xE) run; the others hold the NPC); order 11's other fields, its walking speed and turning, and whether the NPC waits for the player; behaviours from template names; cover, patrol on NAV1; undead types |
| Voices and barks | partial | Tannoys (ENTI 0x8016: speech 22000 + line, "tannoy" text) and script lines (0x8008/0x8009: speech 24000 + line, "scripted" text) play with their subtitles (engine/Speech.cpp; the pairing is read from the original's per-level preload lists, inferred); 0x8011 HUD text shows in the HUD's queues | The tannoy's 0x8067 handler (what its distances and flag c do); what the say order's a and b do; the original's look-at (ours turns the upper body); NPC barks and replies; Dredd's voice events; cutscene speech |

## Sound and music

| Item | Status | Now | Needed |
|---|---|---|---|
| Ambience (PHON emitters) | partial | As the original runs them (0x427480): flag bit 4 starts on, ambient switches, play once / timed repeats / loops, random volume and pitch, linear and box fall-off, scaled by the profile's sound volume | Panning (flag bit 1) and the occlusion test (bit 3) |
| Door sounds | partial | Start, stop, lock, unlock and denied from the mover's nine sounds | The loops |
| Weapon, impact, footstep sounds | missing | | Find their ids (SMAP, exe) and play them |
| Music | partial | Track table (42, numbering confirmed), streaming Bink player with the original's crossfade, credits music, menu music (track 24 on the title and menus, fade-out over 1 s when a game starts), level music from music cues (ENTI 0x18) fired by the level script | Check story levels in play (some start their music from cutscene events, not played yet). Results screen: track 41, no loop, fade 0.5, once it exists; Battle's level table once Battle exists |
| Reverb (MRVB) | missing | | Decode and apply |

## Game flow

| Item | Status | Now | Needed |
|---|---|---|---|
| Front end and profiles | done | Startup movies, title, profile page at every start (no profile is loaded until it), menus | |
| HUD | partial | Drawn in play since round 42 (TTXT was not indexed, so play fell back to the debug HUD); parts shown or hidden by the level script (message 0x800B, hud+0x194); the original's panels, bars, law needle, crosshair, damage arrows, selector and prompts from the user's hud.asr (docs/HUD.md); our invented "Punch!", "Perp down" and "Civilian casualty!" texts removed | Sniper scope, grenade reticle; real law, shield, medi-pack and grenade values (the message queues now clip at 0.48 with 0.8 line steps, and the use target gets the original's corners: docs/HUD.md 3.7b, 3.8) |
| Objectives (objs) | partial | Tab opens page 0x1D, which pauses play and sounds; drawn as its draw method (0x48D8E0) lays it out: the menu panel titled OBJECTIVES, PRIMARY and SECONDARY groups, blue titles, statuses right-aligned by colour with "Arrested: n" for arrest objectives, yellow descriptions while in progress; the side arrows come from the menu atlas. Decoded (docs/OBJECTIVES.md); triggers (5), 0x8001, 0x8002, action slots, HUD texts, rewards, fatal failure, kind 5 arrests; marker points and the objectives' own markers drawn | Counters (kinds 2, 6, 8, 9), rescue (7), kinds 0/1; page 0x1D's scroll; the results page and mission failed screen |
| Startup movies (FMVs) | partial | The sequence (vug, sierra, rebel); our Bink video decoder with the format tables from FFmpeg (LGPL, approved), byte-identical to FFmpeg on 68 synthetic files | Confirm on the user's FMVs (report "movies" section); the original resizes its window to the movie, ours letterboxes; audio/video sync over a long movie |
| Window and full screen | done | The profile's size and full-screen setting; the window stays hidden while loading and shows once they are applied; full screen is checked against the display's bounds (Windows can shift a window that is not in front) and asked again when it is not, also whenever the window comes back to the front (ours); no console window on Windows (output goes to a terminal it was started from) | Loading still runs without pumping window events for a few seconds |
| Icon | partial | The window icon from the .ico a store install keeps beside the game (GOG's goggame-*.ico), read at run time from the player's files | The executable's own icon (Explorer, shortcuts) needs an icon compiled in, which must not be the game's; Steam and disc installs have no .ico beside the data |
| Buttons (ENTI 0x17) | partial | The switch's record, messages 3/4/5/0xF/0x10, press with lists and toggles, use kind 1 and Action (docs/SCRIPTING.md 5b); drawn by its multi-part model with its clips (message 8 plays one). SP_00's 'door_button_on' (8 s), from the play-test's clip dump: the 'button glow' part comes forward from behind the casing (z -0.010 to 0.011) while 'button_no_glow' goes in (0.049 to 0.011); the indicator parts do not move | The model block's fourth word; the timer's use; the press sound (inferred); at the clip's end both button parts sit at the same depth, so which one shows (the light) depends on draw order or on a material change not yet traced |
| Cutscenes (CUTS) | partial | See "Cutscene tracks" above; in levels: camera, letterbox, speech, skip | The clock waiting for the speech stream; which keys skip |
| Level end and level order | partial | The story's order from the original's table (FUN_00565170: sp_00..sp_11, epilogue; sp_02end after sp_02, FUN_00565270), game/Campaign; a complete level (objective action 8) loads the next after 3 s (ours), a cutscene-only level (sp_02end) when its cutscene ends (ours) | The results/scoring screen between levels; the flag 0x6147C4 that gates sp_02end; exits; arcade and deathmatch lists; the end of the story |
| Save and load | missing | Save files found | Decode the save format; write it |
| Multiplayer | missing | Per-level music table found (FUN_00484ba0) | Modes, bots, split screen |
| Difficulty | missing | | Its effect on damage and AI |

## Rendering

| Item | Status | Now | Needed |
|---|---|---|---|
| Software rasteriser | done | Depth buffer, clipping | GPU renderer for speed |
| Lighting | partial | LITE decoded; cutscene models (the menu's props and judges) lit as the original's model shader: three strongest lights, no ambient (docs/FORMATS.md "Level lights") | Characters in levels now lit the same way (shadeActor); props in levels; spot/box lights (flags bit 5); dynamic lights from effects |
| Model gloss | off | Off: the specularshader4 / c0 = 1 guess was far shinier than the original | Trace stage 1's texture, c0 and which coordinate lines the shader keeps |
| Challenge and arrest shouts, rap sheet | partial | E says Dredd's challenge, F his sentence line and shows the rap sheet for 2.5 s (game/RapSheet: crime table, charges by class, buckets, names, his 18 speech categories at 20000..); surrender and arrest clips play in order | Charges from level messages and play events (the tutorial droid's arson); the AI's own speech (10000 + voice x 29) |
| Crash reports | done | The play log gets the crash (exception, step of the frame, and on Windows the call stack with names and lines from the debug build) | - |
| Decals, muzzle flash, blood | missing | | |
| Lip movement | partial | The jaw bone opens with the voice's loudness while a line plays; talk clips from the character's table (ours) | No lip data in the speech files and no lip code found: how the original moves the jaw is not traced |
| Rigid mesh materials | done (check) | The mesh header's fourth word is its material in the file's material table (0x483BF0): the last MTRL before the mesh, through the last TEXT before that MTRL. This textures the props stored after an empty TEXT (SP_00's computers, 100149/100150) | The 8 trailing bytes' second word names another resource (0x476210, not traced) |
| Door brightness | open | Placed objects lit by the three strongest model lights at their placement; one door of the two-door room looks too bright (user). The log now prints each placed object's lights and mean colour | Spot/box lights and their visibility test (0x401FE0); whether the original lights doors this way at all |

## Future work (after the game is complete)

* **Level editor.** The asset viewer (`--browse`: textures, sounds,
  models, levels, animations) and `asura-tool`'s decoders and report are
  the start of one: viewing, exporting and (later) importing and writing
  back levels, entities, scripts and models. Not started; the decoders
  would need writers, and every format's round trip tested on synthetic
  data, before anything is written to the player's files.
