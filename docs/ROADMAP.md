# Roadmap

1. **Inventory** — run `asura-tool survey` and `scan` on the GOG 2.0.0.11
   install. Record the extensions, magics and chunk tags in FORMATS.md.
2. **Containers** — confirm or fix the Asura/AsuraZlb layout. Find out what
   `AsuraCmp` is if it appears.
3. **Resources** — decode `RSCF` names and payloads. Build a virtual filesystem
   that maps resource names to data.
4. **Textures** — decode the texture chunks and add a texture viewer to the
   tool.
5. **Models and levels** — static geometry first, then a free-fly level viewer
   in `jddvd`.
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
