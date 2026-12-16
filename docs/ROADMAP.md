# Roadmap

1. ~~**Inventory**~~ — done with GOG 2.0.0.11 (see FORMATS.md).
2. ~~**Containers**~~ — plain Asura is confirmed. `AsuraCmp` is canonical
   Huffman with a reversed symbol table and LSB-first bits. It decodes the
   real header; the full file is checked in the next report.
   **Installer** — `jddvd --install` imports from a GOG, Steam or retail game
   folder, or from a disc with unpacked data. Discs with packed installer
   archives still need a file listing so we can support them.
3. ~~**Resources**~~ — RSCF is confirmed. A resource index finds data by name.
4. ~~**Textures**~~ — all 2,686 texture chunks decode, and the browser shows
   them. Sounds play in the browser.
5. **Models and levels** — skinned, rigid and multi-part meshes decode and
   show in the browser. Level structure (EMOD) decodes and shows in the
   browser's Levels tab (untextured). Next: the textured level mesh (the "Env"
   resource), skeletons (HSKN), then a free-fly level viewer, which needs a
   real 3D renderer (SDL3 GPU) with a depth buffer.
6. **Audio** — sound banks and music through SDL3 audio.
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
