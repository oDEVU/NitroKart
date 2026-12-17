# PROGRESS — NITRO KART

Chronological build log. Newest entries at the bottom. Each entry:
what was done + evidence (build/test/screenshot).

## 2026-12-17

- **Env survey**: NixOS PC (`nixospc`), 2 AMD GPUs (card0 0x164e, card1
  0x747e), Wayland+X session, nix network OK, `grim` available for
  screenshots, `glslangValidator` via `nix shell nixpkgs#glslang.bin`,
  SDL3 3.4.10 in nixos-26.05. User's `devshell-cpp` =
  `nix develop <nix-config>#cpp` (clang/cmake/ninja/vulkan/sdl3, no
  glslang → project gets its own flake with glslang).
- **Font**: fetched public-domain 8x8 VGA font table
  (dhepper/font8x8) → `src/engine_font8x8.h`.
- **M0 skeleton done**: `flake.nix` (devshell + package + run app),
  `CMakeLists.txt` (shader pipeline via glslang+spv2h.cjs),
  `tools/spv2h.cjs`, `run.sh`, `.gitignore`, docs
  (README/PLAN/DECISIONS/TODO/PROGRESS). git repo initialized.

(next entries appended as work proceeds)