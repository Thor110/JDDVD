# Roadmap

1. ~~**Inventory**~~ — done with GOG 2.0.0.11 (see FORMATS.md).
2. **Containers** — plain Asura is confirmed. Still to do: identify
   `AsuraCmp` (only `envs/Epilogue.pc`).
   **Installer** — `jddvd --install` imports from a GOG, Steam or retail game
   folder, or from a disc with unpacked data. Discs with packed installer
   archives still need a file listing so we can support them.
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
