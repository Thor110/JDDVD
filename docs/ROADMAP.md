# Roadmap

The full list of what still differs from the original is in REMAINING.md.

1. ~~**Inventory**~~ — done with GOG 2.0.0.11 (see FORMATS.md).
2. ~~**Containers**~~ — plain Asura and `AsuraCmp` (canonical Huffman with a
   reversed symbol table and LSB-first bits) are both confirmed on all data.
   **Installer** — `jddvd --install` imports from a GOG, Steam or retail game
   folder, or from a disc with unpacked data. Discs with packed installer
   archives still need a file listing so we can support them.
3. ~~**Resources**~~ — RSCF is confirmed. A resource index finds data by name.
4. ~~**Textures**~~ — all 2,686 texture chunks decode, and the browser shows
   them. Sounds play in the browser.
5. **Models and levels** — skinned, rigid and multi-part meshes are confirmed
   on all data (148 / 811 / 321). The textured level mesh ("Env") decodes on
   all 38 levels and shows in the browser's Levels tab with baked lighting and
   a fly camera (G); E switches to the EMOD structure. Collision hulls (SHAP)
   811/811. EMOD 38/38 and the texture mapping are confirmed. Skeletons
   decode on all 469. Animations (HCAN) decode on all 1801, rotations
   confirmed on the walk cycle. The level view now uses our own
   depth-buffered software rasterizer (`src/render/Rasterizer`):
   perspective-correct, near-clipped, mipmapped and bilinear, alpha-tested
   cut-outs, multithreaded; F switches back to the old painter's sort. The
   level's sky box (SKYB) is decoded and drawn behind it (K toggles); the
   face orientation still needs checking against the original. Later: move
   the rasterizer onto the SDL3 GPU API once the look is settled.
   Fixed after report 27: mesh part counts are triangle counts (strips of count + 2
   indices), which brings back the walls and floors that were missing;
   level materials come from the MTRL after the level's TEXT list, and only
   materials with flag 0x2 are alpha blended (alpha test > 10), as in the
   original. Next: doors, lifts and characters, which entities place
   (the report's "entity models" section looks for how they name their
   models), and the second texture stage (material flag 0x1).
   Fixed after report 28: the original's world is y-down, so levels were
   drawn upside down. Everything is now turned the right way up on load,
   and the jump, jump timer and ground slope limit come from the original
   code. The executable is mapped by area in
   [EXECUTABLE_MAP.md](EXECUTABLE_MAP.md). Next: gravity and walk speeds
   from the report's "player movement globals".
   Round 29: characters (ENTI 0x8001) are drawn with their models through
   the NPC templates; props (ENTI 7) are drawn and solid; other placed
   objects with a model open when the player comes near (doors, for now).
   A first set of game rules (shooting, damage, perps that notice and shoot
   back, challenge, surrender and arrest, a HUD) and the original's walk
   model (forward, back and side speeds, acceleration, crouch) are in; see
   [GAMEPLAY.md](GAMEPLAY.md).
   After the round 29 report: the character table is the executable's own
   78 entries, movement uses the original's speeds, acceleration and
   gravity, every placed object's model hash is read from its 40-byte tail
   (so doors appear), NPC health comes from the templates, and the HUD
   Lawgiver is kept small (F7 hides it) until it is posed on its skeleton.
   After the round 30 report: doors (type 0x13, 224 of 233) now find their
   models. The player starts with fists only, as in the original, and picks
   up guns that armed perps drop.
   Round 31: the original's weapon list, HUD models and string-table rules
   (two slots, pick up with the action key, its prompts) are in; ENTI
   0x8016 is likely the pickups, and the report lists every record.
   Next: place the level's pickups, then pose the HUD weapon and arms from Lawgiver.asr's skeleton (the
   report's "hud weapon" section), the doors' own data. Earlier next: check the character table and NPC
   templates against the report, read the doors' and pickups' own data,
   animate the characters with their HCAN clips, weapon sounds.
6. **Audio** — a multi-voice SDL3 mixer plays the level's ambient emitters
   (PHON/SNDN) in the browser (H). A Bink audio decoder (checked against
   ffmpeg on synthetic files) plays the music and cutscene speech from the
   Sounds tab; confirmed on all 64 game files (report 17). Speech ids
   resolve to the WAVs in `Sounds/en_gmsnd.asr`, and level sounds resolve
   through the per-level sound mappings (`SoundBank`); speech confirmed on
   all 1,391 ids (report 18). Mapping ids are type 3 sound ids, MRVB and
   esfx are per level object, and the executable holds an action and a
   tension music list (report 19). Level ambience plays on 36 of 38 levels
   (report 21), and esfx (debris points per level object) is decoded
   (report 22). The audio data is done; what remains needs gameplay: a music
   player that switches between the sets by mood, reverb per room (MRVB),
   speech triggered by scripts and AI.
7. **Gameplay** — started. `src/game/Character` is a player controller on
   the fixed-step loop: a capsule of three spheres that collides with the
   level triangles, slides along walls, stays on slopes up to about 50°,
   and jumps from a latched press, so a jump can't be lost between frames
   whatever the frame rate. The browser's walk mode (P in Levels) drives it.
   Its sizes and speeds are placeholders until the executable and `plrd`
   give the real ones. Next: the executable report (`asura-tool report` now
   lists Dredd.exe's sections, imports, RTTI class names and gameplay
   strings; see EXECUTABLE.md: not packed, no RTTI, Direct3D 8 and
   DirectInput 8), the player start and entities (ENTI: placement found,
   markers in the browser with N/U), and the navigation mesh (NAV1). Then weapons, AI, scripting and triggers.
   Use the original executable as a behaviour reference: disassemble with
   Ghidra and document the findings in docs/, but do not copy code.
8. **Front end** — first version built from the executable (see
   FRONTEND.md): title, profiles, every single-player menu page, options,
   graphics, controls, key rebinding, loading screen and pause, using the
   game's own string table, fonts, sprites and sounds. Next: the report's
   front-end section gives the exact row labels, default keys and layout
   constants; then save games, credits, splash screens and multiplayer setup.
   Report 27 gave the row labels and default keys (both presets), and the
   in-game controls now use the profile's bindings, mouse look (captured
   while playing) and sensitivities.

## Rules

- No original game assets or code in the repository, ever.
- The engine must stay buildable and testable without game data. Tests use
  synthetic files.
- Read paths from the data case-insensitively (`fs::resolveCaseInsensitive`).
  The data was authored on Windows.
