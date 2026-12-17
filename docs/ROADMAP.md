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
   decode on all 469. Next: animation (HCAN), then a real 3D renderer (SDL3 GPU) with
   a depth buffer in place of the painter's sort.
6. **Audio** — a multi-voice SDL3 mixer plays the level's ambient emitters
   (PHON/SNDN) in the browser (H). Next: sound mappings (RSCF type 5),
   environment effects (esfx, MRVB), speech, and Bink music.
7. **Gameplay** — player controller (movement and jumping on the fixed-step
   loop), weapons, AI, scripting and triggers. Use the original executable as a
   behaviour reference: disassemble with Ghidra and document the findings in
   docs/, but do not copy code.
8. **Front end** — menus, saves, options and rebinding.

## Rules

- No original game assets or code in the repository, ever.
- The engine must stay buildable and testable without game data. Tests use
  synthetic files.
- Read paths from the data case-insensitively (`fs::resolveCaseInsensitive`).
  The data was authored on Windows.
