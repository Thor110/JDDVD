# In-game HUD (the original's, from the executable)

Status: drawn (`src/engine/GameHud.cpp`) from the user's hud.asr / hud2.asr
atlases (TTXT, `src/formats/asura/SpriteAtlas.hpp`), with the positions and
slot names report 38 read from 0x615B64..0x615D00 and 0x6158D0.. . Drawn:
weapon panel (ring, latch, symbols, clip and reserve numbers), health panel
(bar, ring, shield segments, medi-packs), law meter needle, damage arrows,
prompts, crosshair, weapon selector. Ours: the values the game does not track
yet (law 50, one medi-pack, shield 0, no grenades), health and shield
smoothing scaled to 60 fps, the shield segment size (5). If the atlases are
missing, the old debug HUD (ours) is drawn instead. Until round 42 that was always the
case in play: the resource index did not collect TTXT chunks, so the atlases had no sprites.
The log now says which HUD is drawn ("hud: ...").


Sources: the Ghidra export (`008ab051-dreddexe`), `hud.c` (0x4DE900–0x4EA000), and the float table in
report 5111c758 (`.rdata` 0x5E4000..0x600000). The export has **no `.data`**, so every
`DAT_00615bxx/cxx` position below is shown as **[D:addr]**. The next report should dump
0x615B74..0x615D00 as floats, 0x6158D0..0x615B64 (slot names), and 0x5F1170..0x5F1188,
0x5F10E4.., 0x5F1124.. as ints. Ghidra hid some x87 values (`FUN_005b147c` = float→int round).
Those are marked **[FPU]**. Uncertain points are marked **(?)**.

Slot k means sprite-slot entry k. Its sprite index is at 0x6158D4 + 12k. There are 55 entries,
0..54. "hc" = hudcolour `DAT_0067ddf0` (RGB, default 0x4DC7FF). "ha" = hudalpha `DAT_0067ddfc`
(an int 0..255; a console variable).

---------------------------------------------------------------------------------------------
## 0. Coordinate system and scale (important)

* `FUN_005657d0` (called at the start of every HUD frame) and `FUN_00565710` (at HUD init) set:
  * `de2c/de30` = screen width/height in pixels (float). `de68/de6c` = 0 (origin).
  * **`DAT_0067de70` = screenW × f × 0.00078125 (= 1/1280)**. f = 1 normally, 0.75 when
    `DAT_00613d0c`==2 (two-player split), 0.5 when it is 3 or 4 (four-way split).
    `DAT_0067de74` = `de70` (the same value, so the scale is uniform and based on width only).
  * `de84/de88` = 0.3 × de70 (halved in split mode 2). Not used in the HUD range.
* So **the HUD reference canvas is 1280 px wide** (1280×960 at 4:3). Every sprite size and every
  pixel offset is in reference pixels and is multiplied by `de70` (screenW/1280). **Text scale
  arguments are also `de70 × k`**, so glyphs scale the same way.
* `PTR_DAT_00613d08` = the current view: +0..+8 camera position, +0xC..+0x2C a 3×3 rotation,
  +0x3C scaleX, +0x40 scaleY, +0x44 offX, +0x48 offY (the viewport rectangle, normalised).
  Single-player uses (1, 1, 0, 0). Viewport in pixels: left = offX·W, right = (offX+scaleX)·W,
  top = offY·H, bottom = (offY+scaleY)·H.
* `DAT_006238c8/c4` = screen W/H (int). `DAT_0061f884` = frame dt in seconds.
  `DAT_0061f8a0` = game time in seconds.
* `DAT_006238dc` is probably the widescreen flag (?). It enlarges message text from 1.25 to 1.67
  and narrows the message boxes to x 0.1..0.9. In `FUN_004e91e0` its toggle multiplies de70 by
  0.75 or 4/3, but `FUN_005657d0` recomputes de70 right after, so that has no effect.

---------------------------------------------------------------------------------------------
## 1. Primitive draw functions

**Sprite record** (`FUN_00407820(i)` = 0x61D988 + 0x34·i, filled by the TTXT loader `FUN_0043a580`
→ `FUN_00407920`/`FUN_00407a50`): +0 name string (ptr, len, cap), +0xC texture handle,
+0x10 u0, +0x14 v0, +0x18 u1, +0x1C v1 (normalised), **+0x20 texW, +0x24 texH (pixels)**, +0x28
name hash, +0x2C context, +0x30 used flag. The bar-crop code (below) divides a pixel height by
+0x24 to change v0. This shows that the uv values are normalised and +0x20/+0x24 are texture
pixel dimensions (the "sx sy" of the brief).

`FUN_004e1d60(rec, &w, &h, &du, &dv)`: du ≈ u1 − snapped u0, dv likewise (x87 hidden), then
**w = texW·du, h = texH·dv** (×1.0, `5f7918`). So the on-screen size = (u1−u0)·texW × (v1−v0)·texH
reference pixels × de70. The draw helpers snap u0, v0 to texels: round(u0·texW)/texW [FPU].

**Global quad** `DAT_006214e0`: +0x00..+0x1C x0..x3,y0..y3; +0x20..+0x3C uv; +0x40 (0x621520) ARGB;
+0x50 (0x621530) texture handle (0xFFFFFFFF = untextured); +0x54 = 1. Helpers:
`FUN_0041c0f0(q,x,y,w,h)` = axis-aligned positions. `FUN_0041c0b0(q,u,v,du,dv)` = uvs.
`FUN_0041c370(q,cx,cy,w,h,angle)` = a w×h quad centred at (cx, cy), rotated by angle (radians,
sin/cos of half-extents). `FUN_00472fc0(q,1)` submits the quad. `thunk_FUN_00470b00` flushes the
2D batches.

**`FUN_004e3f00(x, y, w, h, u, v, du, dv, tex, flags, rgb, alpha)`**, the core sprite quad:
* colour = alpha<<24 + rgb.
* flag 0x10000: flip V (v += dv, dv = −dv). Flag 0x8000: flip U.
* w ×= de70, h ×= de74.
* Unless flag **0x80** is set, (x, y) go through `FUN_004e1c10`: x ×= de70, y ×= de74 (so
  **positions are reference pixels**), then:
  * 0x400: x += viewport left
  * 0x800: x = viewport right − x
  * 0x1000: y += viewport top
  * 0x2000: y = viewport bottom − y
  * 0x4000: x, y += viewport centre in pixels

  With 0x80 set, x and y are already screen pixels.
* Anchor: 0x1: x −= w/2. 0x4: x −= w. 0x8: y −= h/2. 0x20: y −= h. (Default: top-left.)
  Bits 0x2 and 0x10 appear in calls but are not tested.
* 0x40: build only, do not submit.

**`FUN_004e4040(x, y, rec, flags, rgb, alpha, scale)`**: the whole sprite, size × scale.
`FUN_004e4110(&xy, …)` takes a point.
**`FUN_004e4140(x, y, rec, frame, count, flags, rgb, alpha, scale)`**: one cell of a strip.
Without flag 0x100 the strip is horizontal (w and du divided by count, u += frame·du). With 0x100
it is vertical (the same on h and v). `FUN_004e42b0(&xy, …)` takes a point.
Common flag sets: **0x2824** = from the bottom-right corner, anchored bottom-right. **0x2809** =
from bottom-right, centred. **0x2812** = from bottom-right, top-left anchor. **0x2422** = from
bottom-left, anchored bottom. **0x2409** = from bottom-left, centred. **0x2412** = from bottom-left,
top-left anchor. **0x4009** = offset from screen centre, centred. **0x1489** = screen pixels, centred.

`FUN_004e1a80(x, y, corner)`: one L-shaped **untextured** corner bracket. (x, y) are normalised
viewport coordinates, converted to pixels. Colour = ha<<24 | hc. It draws two rectangles:
horizontal **30 × 6** and vertical **6 × 24** (reference px; `5ee418`=30, `5ee49c`=6,
`5f173c`=24). Corner 0 = top-left, 1 = top-right (the bar extends 24 px left), 2 = bottom-left
(the vertical bar is above y), 3 = bottom-right.

**Text** (core `FUN_00418930`; see fonts_settings_spec.md 1.7):
* `FUN_00419280(x, y, scale, argb, flags, wfmt, …)`. `FUN_004193e0` is the same with a narrow
  format string.
* `FUN_004194a0(rect*, x, y, lineSpacing, scale, argb, flags, fmt, …)` forces flag 0x100
  (x, y relative to rect).
* Flags: 0x1 normalised 0..1, 0x4 h-centre, 0x8 right align, 0x10 viewport transform (coordinates
  normalised to the viewport; the HUD uses 0x10 with or without 0x1), 0x20 bottom align,
  0x40 v-centre, 0x80 word wrap.
* After a draw, `DAT_006212e4` holds the pen y after the last line. The HUD chains text with it.
* All drawing is gated by `DAT_006212dc`. Font: `DAT_00671b08` (Dredd1_24_Outline), selected at
  the start of the HUD frame.
* `FUN_004e08f0(t, x, y, argb, flags, scale)` prints t seconds as "MM:SS:CC" with zero padding
  (t·100; /6000, %6000/100, %100).

**Not draw functions**:
* `FUN_004e0690` = name hash (lower-case A–Z, '\\'→'/', h = h·31 + c). The slot table uses the same
  hash.
* `FUN_004e1d20(model, animHash, loop, blend, …)` plays an animation on a 3D view-model.
  `FUN_004e0a10/0aa0/0b30(state, weapon)` look up animation hashes in the "HUD" anim table (gun /
  left arm / right arm).
* `FUN_00408fb0(vec, out, mat3)` = rotate a vector by a matrix.
* `FUN_004207c0(handle)` = handle → effect object.

---------------------------------------------------------------------------------------------
## 2. Entry points and draw order

The HUD object is 0x2A50 bytes, at player+0x74. Its constructor is `FUN_004e9860`. hud+0 → the
player. `FUN_004e06f0` (at level start, from `FUN_00487100`) does the following:
* `FUN_00565710`: loads `graphics\HUD\hud.asr` and `hud2.asr` and resolves textures.
* Sets hc = 0x4DC7FF.
* Hashes the slot names and looks up their sprites.
* Loads `misc\l_text\names\n_%s.asr`.
* Registers the console variables "hudcolour" and "hudalpha".

**Per-frame update**: `FUN_004e9550(hud, 0)` (from the player update `FUN_004ae5e0`). It runs the
view-model state machine (`FUN_004e8140`) and caches the player's position, health and weapon.
`FUN_004e9550(hud, 1)` resets the HUD (timers, message queues). It is used on respawn and on
level start.

**Render**: the main loop `FUN_00486460` renders each local player twice through the player's
vtable +0x10 → `FUN_004ac4b0`:
1. **3D pass**: hud+0x194 is temporarily set to 1. Only the first-person view-model (arms and gun)
   is drawn (`FUN_004e6ef0`).
2. **2D pass**: hud+0x194 is set to (flags & ~1). The 2D HUD is drawn.

`FUN_004ac4b0` = `FUN_004e91e0(hud)`, then the objectives' own world markers (`FUN_0055dd20`,
outside this range), then the **death overlay** when health ≤ 0 (section 3.14).

**`FUN_004e91e0`** (HUD draw):
1. Select font 0x671b08. Recompute de70.
2. If flags & 1: draw the 3D view-model (`FUN_004e6ef0`). The 2D part runs **only when bit 0 is
   clear**.
3. (Multiplayer team games: hc = team colour from 0x5F1124 table.)
4. 2D order:
   1. `FUN_004e42f0` right panel (weapon/ammo)
   2. `FUN_004e4c90` left panel (health etc.)
   3. `FUN_004e57f0` law meter
   4. `FUN_004e0ff0` arrest rap sheet (layout and rules: docs/GAMEPLAY.md "Challenge and arrest shouts, and the rap sheet")
   5. `FUN_004e7fb0` waypoint markers
   6. `FUN_004e2910` damage direction
   7. `FUN_004e1360` messages and prompts (with a batch flush around it)
   8. `FUN_004e54f0` crosshair
   9. `FUN_004e6940` use-target brackets
   10. `FUN_004e5ae0` sniper scope
   11. `FUN_004e6ce0` weapon selector
   12. `FUN_004e6290` timed icon
   13. arcade only (`DAT_00614114`==2): `FUN_004e26f0` stats
   14. flush
5. Multiplayer only: "Waiting to respawn..." (0x481) at (0.5, 0.625) and so on.
6. `FUN_004e7230`: positions muzzle-flash and shell-eject effects on the view-model (3D).
7. Flush. `FUN_00565870`.

**HUD element flags, hud+0x194** (default 0xFFFFFFFF). Scripts set them with entity message
**0x800B** (`FUN_004ac8b0` → `FUN_004e0c50`). They are reset to −1 with a HUD reset.

| bit | element |
|---|---|
| 0x1 | 3D view-model (pass 1 only) |
| 0x2 | MP death texts |
| 0x4 | crosshair and scope |
| 0x8 | left panel background |
| 0x10 | health bar, low-health pulse, slot-46 overlay (also needed for the ammo bar) |
| 0x20 | 5-segment meter, flash and chase lights |
| 0x40 | lives icons |
| 0x80 | right panel background |
| 0x100 | weapon icon and reload animation |
| 0x200 | ammo (clip) bar |
| 0x400 | grenade icons |
| 0x800 | clip counter |
| 0x1000 | law needle |
| 0x2000 | law dial |
| 0x4000 | weapon-selector frame |
| 0x8000 | weapon-selector icons |
| 0x10000 | weapon-selector highlight |

**Player fields used** (from the constructor `FUN_004abd80` and the state message in `FUN_004ac8b0`):
* +0x50 **health** (byte; 100 = full bar, up to 200 shows white overcharge).
* +0x54 a **0..25 meter** (5 bits; max `5eeb48`=25). Its meaning is not identified (?): armour or
  stamina-like. The HUD reacts when it is draining.
* +0x58 **law meter** 0..100 (starts at 50).
* +0x5C **lives** (story: easy 2, normal 1, hard 0; 2 bits).
* +0x70 inventory. +0x78 sound emitter.
* +0x7D "meter draining" (the new +0x54 is lower than the old one).
* +0x7E "meter below 25 and unchanged for more than 0.2 s" (`5eeb58`).

**Hud+0x170** low 4 bits = damage-direction flags (message byte 3 & 0xF).

**Inventory** (player+0x70; current slot +0x44 ∈ {0, 1}). Getters call the current weapon's vtable:
* id `FUN_004f0950` (+0x28; 3 when holstered or in arrest mode)
* state `FUN_004efc60` (4 = reloading, 0 = idle)
* clip rounds `FUN_004eead0` (+0x2C)
* clip size `FUN_004eee90` (+0x1C)
* reserve rounds `FUN_004eeb10` (+0x3C)
* spread 0..1 `FUN_004eee00` (+0x34 / +0x20)
* zoom `FUN_004eebe0` (+0x18)
* bool `FUN_004eea70` (+0x78; meaning ?)
* slot index `FUN_004eeb30`
* weapon in slot `FUN_004eec00(inv, i)`

Weapon ids (from the view-model names in `FUN_004e77c0`):

| id | weapon |
|---|---|
| 3 | none / arrest |
| 4–9 | Lawgiver, 6 ammo types ("bits_cycle" frame (id−4)/6) |
| 0xA | Perp Pistol |
| 0xB | Judge Shotgun |
| 0xC, 0xD | Law Rod (0xD = zoomed) |
| 0xE | Spit Gun |
| 0xF | Las Rifle |
| 0x10 | Stump Gun |
| 0x11 | Grenade Launcher |
| 0x16 | Las Pistol |

---------------------------------------------------------------------------------------------
## 3. Elements

### 3.1 Right panel: weapon and ammo (`FUN_004e42f0`)
1. **Background**: slot 9 at [D:615b98, 615b9c], flags 0x2824, hc, ha, scale 1 (needs bit 0x80).
2. **Weapon icon**: an 8-cell horizontal strip (bit 0x100).
   * id < 0xC: slot 7, frame id−4 (Lawgiver ammo types 0–5, pistol 6, shotgun 7).
   * id ≥ 0xC: slot 8, frame id−0xC (0x16 → 6).

   Position [D:615bb0, 615bb4], 0x2809, white 0xFFFFFF, ha.
3. **Ammo (clip) bar** (bits 0x200 and 0x10): slot 0 (the same sprite as the health bar), drawn
   **mirrored in U** at [D:615bc8, 615bcc], flags **0xA824** (bottom-right anchored), hc, ha.
   * Fraction f = clipRounds/clipSize (1 if the clip size is 0).
   * Crop: on a copy of the record, v0 += (1−f)·(v1−v0). The height shrinks and the bottom
     anchor keeps it fixed, so **the bar empties from the top**.
4. **Spare clips**: 2 digits (bit 0x800). Slot 4 is a 10-cell digit strip (0–9).
   * n = reserveRounds / clipSize (integer).
   * Tens digit at (D:615bd0 + **17**, 615bd4). Units at (615bd0, 615bd4). Since x is measured
     from the right edge, the tens digit is 17 px further left.
   * Flags 0x2809, white, ha. The tens digit is drawn even when it is 0.
5. **Grenades** (bit 0x400): count = inv+0x68[inv+0x74] (?). Icons are drawn if count > 0, > 1, > 2:
   * slot 43 at **(119, 44)**
   * slot 44 at **(84, 46)**
   * slot 45 at **(56, 62)**

   All flags 0x2809, white, ha.
6. **Reload slider**: slot 5 at (hud+0x100, hud+0x104), flags 0x2812, hc, ha (bit 0x100).
   * x starts at [D:615bb8], y at [D:615bbc].
   * When the weapon state becomes 4 (reload), latch hud+0x1F = 1. While latched, x moves toward
     [D:615bc0] at **160 ref px/s** (`5f1148`). Once x ≤ [D:615be0], set the spin flag hud+0x20.
   * When not latched, x returns to [D:615bb8] at 160 px/s. Once x ≥ [D:615be0], clear the spin.
7. **Spinning part**: slot 6, rotated about its centre. Centre = (viewport right − de70·[D:615ba8],
   viewport bottom − de74·[D:615bac]). Angle hud+0xE8. hc, ha.
   * While spinning, the angle increases at 2π rad/s (`5e854c`) and wraps.
   * When the reload has ended (state 0) and the angle is in (5.6548667, 2π) (`5f1784`), the latch
     hud+0x1F is cleared, so the turn finishes before the slider retracts. Without spin the angle
     is 0.

### 3.2 Left panel: health (`FUN_004e4c90`)
1. **Background**: slot 1 at [D:615b80, 615b84], flags 0x2422 (bottom-left, anchored bottom), hc, ha
   (bit 0x8).
2. **Health bar**: slot 0 at [D:615b88, 615b8c], 0x2422, hc, ha (bit 0x10).
   * Smoothed value s (hud+0xE0, starts at 1): every frame s += (health·0.01 − s)·**0.2**
     (per frame, not per second).
   * If s > 1: overcharge o = min(health·0.01 − 1, 1) and s = 1.
   * Crop as in 3.1 (v0 += (1−s)·(v1−v0)), so the bar empties from the top.
   * If o > 0, draw a second copy cropped by o in **white 0xFFFFFF** on top.
3. **Low-health pulse**: slot 2 at [D:615b90, 615b94], 0x2409, hc (bit 0x10).
   * If s ≥ **0.15** (`5eff3c`): alpha = [FPU] (probably ha).
   * Otherwise the alpha (hud+0xD8, starts at 255) steps by hud+0xDC (±8) every **0.01 s** and
     bounces at <1 or >192. That is a ~0.5 s triangle between 0 and ~200. This alpha is **not**
     scaled by ha.
4. **Overlay**: slot 46 at the same point (615b90/94), 0x2409, white, ha.
5. **5-segment meter** (bit 0x20; player+0x54):
   * Segment size `DAT_0067de58` (a runtime value; 5 is likely (?)). Full segments = value / size.
   * Per segment k = 0..4 (slots **24..28**), the target alpha is 255 (full), the partial fraction
     ×255, or 0 (empty). The stored alpha hud+0xEC+4k moves 10 % of the way to the target each
     frame (starts at 255).
   * All five are drawn at [D:615be8, 615bec], 0x2412, hc, alpha = a/255·ha. The segments are
     presumably drawn in place inside one atlas frame.
   * If value/25 ≤ 0, stop the sound handle at hud+0x140.
6. **Stalled flash** (player+0x7E): slot 10 at [D:615bf0, 615bf4], 0x2409, white.
   * alpha = hud+0x10C/255·ha. hud+0x10C ramps 0↔255 at ±**300/s** (25·12; `5f178c`, `5f1790`).
   * When the flag is off, it resets to 0.
7. **Chase lights** (player+0x7D, draining):
   * Start the looping sound **0x1809** at volume **0.6** on the player emitter (stopped when
     draining ends).
   * Every **0.15 s**, advance the index i = (i+1) & 3 and set light[i] (hud+0x110+4i) = 255.
     All four lights always fade at **255/s**.
   * Drawn with 0x2412, colour 0x0FFFFFFF (as given), alpha [FPU] (probably light[k]·ha/255):
     slot 11 at [D:615c08], slot 14 at [D:615c00], slot 12 at [D:615c10], slot 13 at [D:615bf8].
8. **Lives** (bit 0x40): for i < player+0x5C (max 3), slot 21+i at [D:615c28 + 8i], 0x2412, white,
   ha.

### 3.3 Law meter (`FUN_004e57f0`)
Drawn only when all of these hold: not multiplayer, `DAT_00614179` (1 in story and arcade), and
not mission-failed (`DAT_0066c3d8` ≠ −1).

* Blink b (hud+0xD0, rate hud+0xD4):
  * If law ≥ 1: b = 1.
  * If law ≤ 0: b ramps up at **3/s**; on reaching 1 the rate becomes −3; on reaching 0 it
    becomes +3 again. So it blinks with a ~0.67 s period.
* **Dial** (bit 0x2000): slot 29 at **(92.5, 34.5)**, 0x2824, hc, alpha = round(ha·b).
* **Needle** (bit 0x1000): slot 3, white, alpha = round(ha·b).
  * Target angle = (law·0.01·**124** + **298**)·`DAT_0067de3c`. de3c is degrees→radians
    (the constructor sets hud+0xCC = de3c·360). So law 0 → 298° and law 100 → 422° (62°),
    a 124° sweep.
  * Smoothed per frame: a += (target − a)·0.5 (hud+0xCC).
  * Pivot P = (right − de70·[D:615bd8], bottom − de74·[D:615bdc]) (`FUN_004e1c10` with 0x2800).
  * The quad centre = P − (cos a, sin a)·**82**·de70. The quad is rotated by a.

### 3.4 Crosshair (`FUN_004e54f0`; bit 0x4)
* Hidden when any of these hold: id is 0xD or 3; id is 0xF with zoom > 1; the rap-sheet timer
  hud+0x14C > 0.
* Sprite:
  * id 0x11 (grenade launcher): slot 18, whole, at [D:615c18].
  * id < 0xA: slot 15, frame id−4 of **6**.
  * id < 0x10: slot 16, frame id−0xA of 6.
  * Otherwise: slot 17, frame id−0x10 of **2** (0x16 → 1).

  Position `DAT_0067de08` (no write found, so presumably (0, 0) = exact screen centre), flags
  0x4009, hc.
* Pulse p (hud+0x138, step hud+0x134):
  * When `FUN_004eea70()` is false: every **0.02 s** p += step (±16), bouncing at 0x44 and 255.
  * When it is true: p = 255.

  alpha = round(p/255·ha).
* Ids other than 0x11: spread σ = `FUN_004eee00` (0..1). **scale = 1+σ** and
  **alpha = min(255, (1.2−σ)·alpha)**.

### 3.5 Sniper scope (`FUN_004e5ae0`; bit 0x4)
Shown for id 0xD or 0xF when zoom (weapon vtable +0x18) > 1. Fade: α = min(zoom−1, 1)·ha. All
flags are relative to the screen centre (0x4000).

* Id 0xF (Las Rifle):
  * Slot 32 at (2.45, −4.5) with 0x400C, and mirrored in U and V at (−2.45, 4.5) with 0x1C00A.
  * 6 marks: slot from table 0x5F1170[k] (int entry numbers, not exported; probably 33..38 (?))
    at [D:615c60 + 8k] (0x4009) and mirrored at [D:615c90 + 8k] (0x1C009).
  * Their alpha is [FPU], clamped to 0..255 when the weapon state is 0xD (charging).
* Id 0xD (Law Rod): slot 31 at the four corners (±2.5, ±2.5) with flips:
  * (−2.5, 2.5) 0x4022
  * (2.5, 2.5) 0xC024
  * (−2.5, −2.5) 0x14012
  * (2.5, −2.5) 0x1C014
* Both:
  * Slot 42 at (2, 145) 0x400C and (−2, 145) 0xC00A.
  * Two 3-digit numbers (slot-4 digits, 0x4009): x = −70, −52, −28 and 28, 46, 70, at y 147.
    The values are [FPU] (probably range and zoom (?)).
  * Slot 39 at (−40, 153) and (58, 153).

  All in hc with alpha α.

### 3.6 Weapon selector (`FUN_004e6ce0`)
Base B = ([D:615cc0], [D:615cc4]), measured from the top-right (0x1800).

* Frame (bit 0x4000): slot 49 at (B.x, B.y + **2.825**) 0x1821, and mirrored in V at
  (B.x, B.y − 0.825 − 2) 0x11811, hc, ha.
* Highlight (bit 0x10000): slot 52 (0x615b44), then slot 48 (0x615b14), both at
  (B.x, B.y ± 0.825).
  * Current slot 0: +0.825, 0x1821.
  * Current slot 1: −0.825, flipped 0x11811.

  White, ha.
* Icons (bit 0x8000): for slots i = 0, 1 holding a weapon, `FUN_004e60a0` draws at
  (B.x, B.y − **40** + **86**·i), flags **0x1909** (top-right, centred, vertical strip), white,
  alpha ha (selected) or round(ha·**0.75**), scale 1.
  * Strip choice: id 0 → slot 53 (4 cells). id ≤ 0xE → slot 50 (5 cells). Otherwise slot 51
    (4 cells).
  * Cell: 0xA, 0x10 → 1. 0xB, 0x11 → 2. 0xC, 0xD, 0x16 → 3. 0xE → 4. Otherwise 0. So all
    Lawgiver types share cell 0.
  * `FUN_004e61b0` (slot 53, cell 1: 1, 15 → 2, 3 → 3, 25 → 1) is used only by multiplayer
    kill messages.

### 3.7 Damage direction (`FUN_004e2910`)
* Bits of hud+0x170: bit0 → timer +0x174, bit1 → +0x178, bit2 → +0x17C, bit3 → +0x180. Each set
  bit (re)starts its timer at **1.5** and sets +0x16C = 1. If `DAT_006214d8` (an option byte from
  `DAT_006847c4`, probably invert/mirror (?)) is set, bits 0 and 1 are swapped first.
* Each timer > 0 draws slot 30, **red 0xFF0000**, alpha = min(255, round(ha·t)). The timer drops
  by 2·dt, so it is visible for 0.75 s and fades during the last 0.5 s.
* The quad is centred at screen centre + de70·offset and rotated:

| timer | offset | rotation |
|---|---|---|
| +0x17C | [D:615c40/44] | 0 |
| +0x180 | [D:615c48/4c] | π |
| +0x174 | [D:615c50/54] | 3π/2 |
| +0x178 | [D:615c58/5c] | π/2 |

* So bit 2 is the unrotated sprite (front?) and bit 3 is the back.

### 3.7b Use-target corners (`FUN_004e3000`, `FUN_004e1a80`)
For a target in line of sight (the caller checks with a ray, export ~172100), `FUN_004e3000`
projects the eight corners of the target's box (+0x84: min and max, turned by its orientation)
to the screen and takes the least and greatest x and y; a target whose centre is behind the
eye is skipped; without a box it uses (−0.25, −0.25, 0.25, 0.25) from 0x615CE8, divided by the
distance. Each of the four corners is drawn by `FUN_004e1a80(x, y, index)` as two filled bars in
hudcolour at the HUD's alpha, in units of de70 (width / 1280):

* a bar **30 × 6** (0x5EE418, 0x5EE49C): from x at corners 0 and 2, ending 6 right of x at
  corners 1 and 3 (x − 24); its top at y;
* a bar **6 × 24** (0x5F173C) at x: below the first (y + 6) at corners 0 and 1, above y at
  corners 2 and 3 (y − 24).

Index 0 is top-left, 1 top-right, 2 bottom-left, 3 bottom-right. Ours: drawn around our use
ray's target (a door's moved box, a button's posed box, a character's radius and height), in
`GameHud::useCorners` and `AssetBrowser::hudUseBox`.

### 3.8 Messages, subtitles and prompts (`FUN_004e1360`, fed by `FUN_004e3b00`)
`FUN_004e3b00(type, strId, table)` comes from entity message **0x8011** (scripts) and from the
objective code: type 1 with 0x252 "Objectives Updated", 0x269 "Objective Complete", 0x3D7
"Objective Failed", then the objective text.

* table 0 → main LTXT; otherwise a named text table (`FUN_00403960`).
* **Type 0 or 3** → queue A (type 3 = subtitle, only if `DAT_0061415c`+4, the subtitles option,
  is on).
* **Type 1 or 2** → queue B.
* Duration = max(len·**0.1**, **2**) s.
* Entries are 0x1C bytes: {active, new, strId, table, alpha, expiry time, customBuf, rgb = hc}.
* Implemented in `GameHud::addText` / `textQueues` (engine/GameHud.cpp);
  the sources are 0x8011 to player 1, the tannoys and the say-line order
  (docs/SCRIPTING.md 7, 7a). Not yet: widescreen (x 0.1..0.9, scale 1.67),
  the rap-sheet pause, the mission-failed text, multiplayer chat.
* Queue A holds 4 entries (+0x198, count +0x208). Queue B holds 2 (+0x20C, count +0x244). When a
  queue is full, the oldest entry is dropped.
* Multiplayer chat (`FUN_004e22a0`) also goes into A, with 10 custom 0x400-byte text buffers at
  +0x248.

Each frame, when the rap sheet is not shown:
* **Queue A**:
  * alpha = min(expiry − now, 1), so it fades over the last second. Expired entries are removed.
  * A new entry plays sound **0x1786**.
  * Draw from the newest entry to the oldest with `FUN_00418930` in a rect
    ([D:615cc8] **0.2**, [D:615ccc] 0.48, [D:615cd0] **0.8**, y). Widescreen: x 0.1..**0.9**.
  * y starts at [D:615cd4] **0.9**. Each next entry uses y = previous pen y (`DAT_006212e4`) − **0.01**.
  * Line spacing **0.8**, flags **0x1B0** (rect-relative, wrap, bottom-aligned, viewport).
  * Scale de70·**1.25** (1.67 widescreen); chat 0.75.
  * Colour (round(ha·alpha))<<24 | rgb.
  * `FUN_00418930` draws only the lines that reach into the rect, so nothing goes above
    **0.48** of the screen however many lines the four entries wrap to; wrapped lines advance
    0.8 of the font's height (its `param_5`), the first line is a full height.
  * Ours since this round: the 0.48 clip (queue B: 0.15, its rect 0x615CD8 is 0.2, 0.15, 0.8,
    0.45) and the 0.8 line step (`UiFont::draw`'s `lineStep` and `clipTop`). Before, our lines
    advanced a full height with no clip, which the user saw flood the screen.
* **Mission failed** (`DAT_0066c3d8` == −1): queue B is not drawn.
  * A 2.5 s cycle timer (+0x14) plays sound **0x1788** each cycle.
  * While t > 0.75, draw **0x326 "Mission Failed"** at (0.5, 0.425), red 0xFFFF0000, scale
    de70·1.25 (1.67), flags 0x14.
* **Otherwise queue B** (centre prompts):
  * Same fade and removal as A.
  * The "new" sound 0x1786 is limited to one every **2 s** (+0x168).
  * Rect ([D:615cd8] **0.2**, [D:615cdc] 0.15, [D:615ce0] **0.8**, y). Widescreen 0.1..0.9.
  * y starts at [D:615ce4] **0.45**, then previous − 0.01.
  * Spacing 0.8, flags **0xB4** (centred, wrap, bottom-aligned, viewport), scale de70·1.25 (1.67).
  * Colour from ha·alpha.
* **Hint**: if hud+0x128 ≠ 0 and queue B is empty, string `0x5F10E4[hud+0x128]` is drawn in the
  rect (0.1, 0, 0.9, 1) at (0.5, **−0.075**), spacing 0.8, flags 0xC5, scale de70·1.25 (1.67),
  hc + ha.
* While the rap sheet is up, the expiry times of both queues are pushed forward by dt, so they
  pause.

### 3.9 Arrest rap sheet (`FUN_004e0ff0`)
Triggered on an arrest: `FUN_004ac8b0` adds the charges, then calls `FUN_004e2280(perp type)` and
sets the timer hud+0x14C = **2.5 s**. While the timer is > 0:

* Text in hc + ha, scale de70·**1.2**. Labels use flags **0x18** (right-aligned, viewport) at
  x 0.37; values use **0x10** at x 0.39.
* y 0.25: "Name :" (0x30) and "first, last" or "first, last 'nick'".
  * The names come from the "names" table: first id 0..98, last id 100..198 (or 200..298 for
    perp class ≠ 1), nickname 300..387 with a 1/3 chance. They are picked once (+0x154).
  * Perp type 0x21 shows "Necrus" (0x1A0).
* y 0.29: "Charges :" (0x31). Each charge is wrapped text in the rect (0.39, y, **0.79**, y+0.8),
  flags 0x92. The next y = pen y + 0.01. The crime table is 0x6174A0 (0x14 bytes: string id,
  months).
* Then "Sentence :" (0x32):
  * "Life" (0x41) when the total is 1200 months.
  * Otherwise "%ls %ls" with a number and Year/Years/Month/Months (0x3D/0x3E/0x3F/0x40).

### 3.10 Waypoint / objective markers (`FUN_004e7fb0` → `FUN_004e6330(pos, rgb, showDist=1)`)
Implemented (GameHud::markers; sprites slot 19 `objective_marker_diamond`, slot 20
`objective_marker_pointer`). The marker list is the ENTI 0x800B points and the objectives' own
markers (docs/OBJECTIVES.md section 5).
For every entity in list 0x67DD0C with +0x6C bit 0. Colour = entity+0x70 if bit 2 is set,
otherwise hc. Alpha = ha. Not drawn when mission failed.

* Project the position (normalised). d = (sx − 0.5, sy − 0.5).
* **Off-screen** (behind the camera, or outside the ellipse r² = **0.16**, i.e. r = 0.4, using
  `DAT_006445e8/ec`): draw arrow slot 20 on that ellipse at 0.5 + d·t, rotated to point at the
  target (acos with (0, −1), sign from x, + π).
* **On-screen**:
  * Distance D to the camera. Scale k = 1 if D < 20, else 1 − (D−20)·**0.02**. Scale 0.5 when
    D ≥ 45 with showDist. ×1.5 in split screen.
  * If D < **45** and there is a clear line of sight (`FUN_004a8490`): arrow slot 20 at
    (x, y − de70·k·**20**), screen pixels (0x1489).
  * Marker slot 19 at (x, y), 0x1489, scale k.
  * Text **"%3.1f m"** (D) at (x + 10s, y + 10s) with s = de70·k·**1.5**, text scale s, flags 2
    (pixel coordinates), same colour.

### 3.11 Use-target brackets (`FUN_004e6940` → `FUN_004e3000`)
* For entities in list 0x67D5A8: a 2 m ray (`5efe50`) from the player toward the entity centre
  must hit that entity.
* Project the 8 corners of its box (entity+0x84 min/max, rotated). Draw corners 0..3 of
  `FUN_004e1a80` at the min/max of the projections.
* Without a box: corner offsets [D:615ce8..615cf4] / distance × aspect (vp.scaleY/scaleX) around
  the projected centre.

### 3.12 Timed icon (`FUN_004e6290`)
When `_DAT_0066c3cc` ≠ 0 (set to 1 by `FUN_00485c00`, no direct caller; perhaps "game saved"
(?)), the timer hud+0x18 = **1.25 s**. While it is > 0, draw slot 54 at (0, **−400.5**) relative
to the centre (0x4009), hc, alpha [FPU] (clamped 0..255), scale **1.25**.

### 3.13 Arcade stats (`FUN_004e26f0`, only when `DAT_00614114`==2)
* Origin: x = viewport-left/W + **0.05**, y = viewport-top/H + **0.055**. Lines are **0.04** apart.
* Text in hc + ha, scale de70·1.25, flags 1.
* Line 1 (if `DAT_00614175`): "%s / %d" (format and values hidden [FPU]).
* Next line (if `DAT_00614174`): time "MM:SS:CC". It shows elapsed time `DAT_0066c41c`, or the
  countdown `DAT_00614170` − elapsed when the limit is > 0.
* Next line (if `DAT_00614176`): "Kills: %d" (0xCC).

### 3.14 Death overlay (`FUN_004ac4b0`, after the HUD)
When health ≤ 0 (unless a special state 3 applies): a full-viewport quad textured
`\specialfx\deathoverlay.tga`, red 0xFF0000, uv 0..1.
* The alpha is **160** fixed. While flag +0x68 is set, it is timer·0.2·160, where the timer
  starts at **5 s** (+0x64), so it fades from 160 to 0 over 5 s.
* In multiplayer or with 2+ players, also "Press <Action> to continue" (0xA5) at (0.5, 0.65),
  scale de70·1.8, white.

### 3.15 Unreferenced: objectives list (`FUN_004e0de0`)
No direct caller was found. It is drawn while hud+0x164 > 0:
* "OBJECTIVES:" at (0.1, 0.25), scale de70·**1.75**, white, flags 1.
* For each active objective:
  * Title at (0.1, y), scale de70·1.5, y from 0.35.
  * Description wrapped in the rect (0.2, y+0.06, 0.7, 0.8), scale de70·1.25, **yellow
    0xFFFFFF00**, flags 0x81.
  * Status via objective vtable +0x30 at (0.725, y).
  * Next y = pen y + **0.05**.

---------------------------------------------------------------------------------------------
## 4. 3D first-person view-model (pass 1; `FUN_004e6ef0`, `FUN_004e77c0`, `FUN_004e8140`)
* The arms (`HUD_DreddLeftArm`, `HUD_DreddRightArm`, hud+0x184/0x188) and the gun model (+0x18C)
  have these names: `HUD_Lawgiver` (+ `HUD_Lawgiver_bits` on "attachments", animation
  `HUD_Lawgiver_bits_cycle` at (id−4)/6), `HUD_Perp_Pistol`, `HUD_JudgeShotgun`, `HUD_LawRod`,
  `HUD_SpitGun`, `HUD_LasRifle`, `HUD_StumpGun`, `HUD_Grenade_Launcher`, `HUD_LasPistol`, and
  `HUD_Manacles` for arrests.
* Animations: per weapon state, from the "HUD" animation table (e.g. `HUD_RDreddArm_Fidget_1/_5`,
  `..._Reload_2/_3`, `HUD_*_Arrest`). Blend 0.1–0.3.
* **Clip lookup** (`FUN_004e0b30` right arm, `FUN_004e0aa0` left arm, `FUN_004e0a10` gun): the
  table set "HUD" has three stances, numbered by the name list at 0x613E50 (`FUN_0042d560`):
  **RIGHT ARM 0, LEFT ARM 1, WEAPON 2** (14 rows x 23 columns). Row = the weapon manager's
  action (`FUN_004eecd0`), column = the HUD weapon id (`FUN_004f0950`; **3 = nothing in hand**,
  so fists are column 3 and the WEAPON layer's column 3 is empty). Action 12 reads row 0; a row
  or column past the table reads 0; an empty cell falls back to row 0 of the same column, and an
  empty result plays nothing new. Cells hold the clip name's hash (`FUN_00433160`, the same hash
  as text tables).
* **Actions** (`FUN_004eecd0`): 7 while the melee flag (+0x55, set by `FUN_004efff0` when the
  melee key is pressed at rest) is up; 8 arrest (+0x5D, `HUD_Manacles`); 9/10 the weapon change
  (+0x90 and +0x7C timers, 0.5 s); 11 a 0.35 s timed action with sound 0x17FF; otherwise the gun's
  own state (0 rest, 1 and 2 firing, 3 reload, 4–6, 13). The update `FUN_004e8140` plays rest
  looping, the others once with blends 0.1 (3, 4, 7, 13), 0.2 (9), 0.3 (8) or 0, and goes back to
  rest (blend 0.1) when all three models have finished.
* The arms are skinned meshes with one strip and no parts; their texture is the one named after the model, else `\\hud\\arms\\arm.tga` (a string in the exe's data, no code reference found: inferred).
* **Our implementation** (engine/ViewArms.cpp, game/ViewArms): the arms and gun load from
  HudCore.asr and PCChars, play their table clips (rest, melee on a punch, reload, and row 1 for a
  shot: which of 1 and 2 is the plain shot is ours), and are drawn at the offset below with the
  bob. Not yet: the Lawgiver "bits" model, the fidgets (`FUN_004e0bb0`), the 9/10 weapon change,
  the arrest and the timed action, and the model lighting.
* Rendered at the camera plus **(0.1, 0.2, −0.5)** ([D:615b74..7c]) in camera axes (the data's:
  x right, y down, z ahead), with the camera's rotation; the models' own space is camera space.
* Bob: y −= sin(φ)·**0.015**. φ advances at **1.8 rad/s** in character state 0x10. Otherwise it
  advances at |horizontal speed|·**1.3** + 0.5, ×1.3 again while φ is in (π/2, 3π/2).
* "Weapon Linked" (orange 0xFFFFAA00) is debug text. Muzzle and eject points are read from the
  model nodes "muzzle", "eject", "eject02".

---------------------------------------------------------------------------------------------
## 5. What hides or changes the HUD
* **hudalpha** (`DAT_0067ddfc`): the alpha of almost every element. Exceptions: the low-health
  pulse, and the red text (fixed colours with full alpha). It is also set by `FUN_004af490`
  [FPU value].
* **hudcolour**: the tint of panels, bars, crosshair and text.
* **hud+0x194 element flags**, set by script message 0x800B (section 2); applied in
  `GameHud.cpp` since round 41 (SP_00 starts with 7, the crosshair only). The spinning reload
  ring has no bit of its own in our notes; it follows the latch's (0x100). Scripts use it to hide
  parts during scripted scenes. No cutscene test exists in the HUD code itself. The HUD draw is
  reached only through the player render (`FUN_004ac4b0`).
* **Pass split**: bit 0 means 3D model only.
* The rap-sheet timer hides the crosshair and pauses messages.
* Mission failed (`DAT_0066c3d8` == −1): "Mission Failed" replaces prompts. The law meter and
  markers are hidden.
* Health ≤ 0: death overlay.
* `DAT_006212dc` disables all text.
* Zoom > 1 on 0xD/0xF hides the crosshair and shows the scope.

## 6. Data still needed (for the next report)
* `.data` floats 0x615B74..0x615CF4: all positions above.
* Slot names 0x6158D0+12k (55 entries).
* Ints at 0x5F1170 (6 scope entries), 0x5F10E4 (hint strings), 0x5F1124 (team colours).
* The runtime value of `DAT_0067de58` (meter segment size) and of `DAT_0067de3c`.
* hud.asr/hud2.asr TTXT records for slots 0, 4, 7, 8, 15–17, 50/51/53 (cell counts above).
