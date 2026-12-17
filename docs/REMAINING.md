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
| Doors and lifts (ENTI 0x13) | partial | Path, speed and start/stop sounds decoded; they move when the player is within 3 units (ours) | Decode triggers (0x14) and the CTTR/CTAC/CTEV/CTAT event chunks that open them; locked doors; make them solid |
| Trigger volumes (ENTI 0x14) | missing | 840 boxes found in the report | Decode fields, fire their CTEV events |
| Script events (CTTR, CTAC, CTEV, CTAT) | missing | Samples in the report | Trace their reader in the exe; run conditions and actions |
| Stored messages (SMSG) | blocked | Dumped by the report | Decode; send them as the original does (FUN_0043cf00) |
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
| Pickups placed in levels | blocked | ENTI 0x8016 is probably not pickups (id plus distance pairs, more like sound emitters); the report now tests its id against each level's sound names | Find the real pickup entity type |

## Characters

| Item | Status | Now | Needed |
|---|---|---|---|
| Placement and models | done | ENTI 0x8001 → NPC template → PCChars model | |
| Skinned animation | partial | Skinning from HSKN + HCAN; idle, walk and death clips chosen by name (ours) | Choose clips through the ATBL animation tables as the original does; blending between clips |
| Animation tables (ATBL) | blocked | Samples now in the report | Decode rows/columns/names; trace FUN_0042d830 and FUN_004e0a10 |
| First-person arms (HMPT) | missing | HUD weapon model only | Arms posed by HMPT and HUD clips |
| AI | partial | Idle, alert, attack, surrender (ours) | Behaviours from template names; cover, patrol on NAV1; undead types |
| Voices and barks | missing | Speech ids resolve | Play the right lines at the right events |

## Sound and music

| Item | Status | Now | Needed |
|---|---|---|---|
| Ambience (PHON emitters) | done | On in play, scaled by the profile's sound volume | |
| Door sounds | done | Start and stop ids from the mover record | |
| Weapon, impact, footstep sounds | missing | | Find their ids (SMAP, exe) and play them |
| Music | blocked | Message 0x35 found: fade, track (0 = fade out), loop; played by FUN_004271e0 | Find the track name table and the level cues; the report now scans for both |
| Reverb (MRVB) | missing | | Decode and apply |

## Game flow

| Item | Status | Now | Needed |
|---|---|---|---|
| Front end and profiles | done | | |
| Objectives (objs) | missing | 24 chunks found | Decode, show and complete objectives |
| Cutscenes (CUTS) and Bink video | missing | | Play in-engine cutscenes; Bink videos need a decoder of our own |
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
