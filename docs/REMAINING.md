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
| Level geometry, materials, sky | done | Drawn from EMOD/TEXT/MTRL/SKYB, y-down data turned to y-up | Lighting (LITE) and lightmaps |
| Level collision | done | Static triangles | Doors and lifts added as moving collision |
| Doors and lifts (ENTI 0x13) | partial | Path, speed and start/stop sounds decoded; all door meshes local; they move when the player is within 3 units (ours) | Find what opens them (trigger volumes 0x14, stored messages); locked doors; make them solid |
| Trigger volumes (ENTI 0x14) | missing | 840 boxes found in the report | Decode fields, fire their CTEV events |
| Cutscene tracks (CUTS, CTTR, CTAC, CTEV, CTAT) | missing | They are cutscene data (camera, actors, events), not level triggers | Decode; play cutscenes in the engine |
| Stored messages (SMSG) | partial | Decoded (lists of id, target, payload); the music message is handled | Find which entity sends which list and when; handle the other ids |
| Props (type 7) | done | Drawn and solid | Breakable props |
| Glass (type 6) | missing | | Shatter on hit |
| Lights (0x11), particles, esfx | partial | esfx decoded in the browser | Draw lights and particle effects in play |
| Weather (WTHR) | missing | | Decode and draw rain/fog |
| Navigation (NAV1, MLIN) | missing | Dumped by the report | Decode; AI paths on it |

## Player

| Item | Status | Now | Needed |
|---|---|---|---|
| Movement, jump, crouch | done | Constants from the exe | Ladders, ledges, swimming if any |
| Punching | partial | Melee hit | Original damage, reach and timing |
| Weapons and slots | partial | Two slots, pick up and swap with action, HUD names from the string table | Weapon stats (damage, rate, clip, spread) from the exe; reload |
| Lawgiver ammo types (4..9) | missing | Names known (0x369..0x36E) | Switching, effects of each ammo type |
| Grenades | missing | | Throw, bounce, explode |
| Medi-paks, shield | missing | String ids known | Up to 3 medi-paks, auto use at 0 health, shield pickup |
| Lawmeter and arrests | partial | Surrender and arrest states | Lawmeter scoring, manacles HUD, penalties for killing |
| Judgement (SJS) | missing | | Original rules |
| Pickups placed in levels | blocked | ENTI 0x8016 is not pickups as far as the data shows (an id plus distance pairs); its ids are neither level sound names nor speech ids | Find the real pickup entity type |

## Characters

| Item | Status | Now | Needed |
|---|---|---|---|
| Placement and models | done | ENTI 0x8001 → NPC template → PCChars model | |
| Skinned animation | blocked | Skinning from HSKN + HCAN; clips from the character's slave and master ATBL tables (stand, walk, death, surrender; rows matched by name: ours), in game/ActorClips. Characters are reported not to move in play | The report's "character animation" section shows per model the skeleton, the clips found and how far each moves the mesh; fix whatever it shows. Then: which cells the original reads per state; aim stances; blending; layered clips (Fettle, shot, reload) |
| Animation tables (ATBL) | partial | All 274 decoded: master and slave tables, stances, row and column names | Trace how FUN_0042d830 / FUN_004e0a10 pick cells; the HUD arm tables |
| First-person arms (HMPT) | missing | HUD weapon model only | Arms posed by HMPT and HUD clips |
| AI | partial | Idle, alert, attack, surrender (ours) | Behaviours from template names; cover, patrol on NAV1; undead types |
| Voices and barks | missing | Speech ids resolve | Play the right lines at the right events |

## Sound and music

| Item | Status | Now | Needed |
|---|---|---|---|
| Ambience (PHON emitters) | done | On in play, scaled by the profile's sound volume | |
| Door sounds | done | Start and stop ids from the mover record | |
| Weapon, impact, footstep sounds | missing | | Find their ids (SMAP, exe) and play them |
| Music | partial | Track table (42, numbering confirmed), streaming Bink player with the original's crossfade, credits music, message 0x35 handled | Where story and arcade levels send 0x35 (not in SMSG); menu music (no music call in the front-end code: the only front-end call is the credits page; the menus' music likely comes from the same unknown source as the levels', the sp_menu level); Battle's level table once Battle exists |
| Reverb (MRVB) | missing | | Decode and apply |

## Game flow

| Item | Status | Now | Needed |
|---|---|---|---|
| Front end and profiles | done | Startup movies, title, profile page at every start (no profile is loaded until it), menus | |
| Objectives (objs) | missing | 24 chunks found | Decode, show and complete objectives |
| Startup movies (FMVs) | blocked | The sequence (vug, sierra, rebel) is in place and a Bink video decoder of our own is written and tested on synthetic files; it stops at the format's constant tables, so the movies are passed over | The Bink format's constant tables: 15 Huffman code tables, the run-length table, 16 run scan patterns, the DCT scan and the intra/inter dequantisation tables. Where they come from is the user's call (see the round's question) |
| Cutscenes (CUTS) | missing | | Play in-engine cutscenes |
| Level end and level order | missing | | Exits, next level, scoring screen |
| Save and load | missing | Save files found | Decode the save format; write it |
| Multiplayer | missing | Per-level music table found (FUN_00484ba0) | Modes, bots, split screen |
| Difficulty | missing | | Its effect on damage and AI |

## Rendering

| Item | Status | Now | Needed |
|---|---|---|---|
| Software rasteriser | done | Depth buffer, clipping | GPU renderer for speed |
| Lighting | missing | Flat colours | LITE lights, vertex lighting |
| Decals, muzzle flash, blood | missing | | |
