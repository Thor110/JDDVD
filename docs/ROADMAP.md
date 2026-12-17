# Roadmap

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
   confirmed on the walk cycle. Next: a real 3D renderer (SDL3 GPU) with a
   depth buffer in place of the painter's sort.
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

## Rules

- No original game assets or code in the repository, ever.
- The engine must stay buildable and testable without game data. Tests use
  synthetic files.
- Read paths from the data case-insensitively (`fs::resolveCaseInsensitive`).
  The data was authored on Windows.
