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
- **Engine**: math.hpp (Vec2/3/4, column-major Mat4, perspective/lookAt/
  rotY/rotX, Rng), mesh.hpp/cpp (MeshBuilder: quad/box/cylinder/cone),
  font.hpp/cpp (atlas + HudBatcher), 6 GLSL shaders (scene/sky/hud),
  vulkan_context.cpp (instance→device→swapchain→renderpass→framebuffers→
  descriptors→UBO ring→sync→uploads), renderer.cpp (pipelines + draw API).
- **Crash #1 fixed**: framebuffers were created before the render pass
  (null handle → SIGSEGV). Reordered init. Evidence: coredumpctl stack
  (`createFramebuffers` ← `init`), fixed, rebuild clean.
- **Crash #2 fixed**: staging buffers in `uploadImage`/`createVertexBuffer`
  were never `vkBindBufferMemory`'d → RADV deref'd unbound BO in
  `CmdCopyBufferToImage` (font atlas upload). Fixed both. Evidence:
  coredumpctl (`radv_get_copy_flags_from_bo` ← `uploadImage` ←
  `createFontAtlas`).
- **Nix trap found & fixed**: nixos-26.05's SDL3 audio stack
  (alsa/lame/vorbis/opus) needs GLIBC_2.43+ but the branch ships glibc
  2.42 → broken link AND runtime. Flake switched to **nixpkgs-unstable**
  (SDL3 3.4.20, 0 missing deps — verified with ldd). `flake.lock`
  updated + committed. Devshell binaries now link; `nix build`
  derivation is the runnable artifact (self-contained, glibc 2.44).
- **Game logic (pure CPU, headless-testable)**: track.cpp (closed
  Catmull-Rom circuit, 512 samples, ~1137 m, road+curbs+boost pads+
  checker start line+banner+grandstands+trees+rocks, item boxes at
  t=0.30/0.55/0.85), kart.cpp (throttle/brake/reverse, speed-scaled
  steering, drift→mini-turbo, boost/slow timers, off-road drag,
  respawn, continuous-progress lap counting), ai.cpp (lookahead racing
  line + lateral wander + rubber-band skill), race.cpp (4 karts: YOU/
  COMET/BLITZ/VOLT, 3 s countdown, item boxes BOOST/MEGA/BOO, kart
  collisions, standings), audio.cpp (SDL3 stream synth: engine hum,
  countdown beeps, GO, pickup, lap, boost whoosh, fanfare), game.cpp
  (menu/racing/paused/results states, chase + orbit cameras, WASD/arrow
  input with edge detection, HUD: lap/pos/time/best/speed/countdown/
  messages/minimap, --auto drive).
- **main.cpp**: CLI (--selftest/--auto/--seconds/--validate/--width/
  --height/--seed) + headless selftest with physics invariants.
- **Bug: wrong plane**: `defaultControlPoints()` put the 2D circuit in
  {x, y, 0} instead of {x, 0, z} — track built on the XY plane, progress
  projection nonsense (selftest: `progress -247.75`). Fixed to XZ.
- **Bug: lap projection flicker**: nearest-index flicker at the start/
  finish seam made `projectProgress` jump backwards. Rewrote with
  sub-sample tangent projection + wrap selection (k = lround((prev-s)/L)).
- **Bug: brake → reverse**: brake decelerated past 0 into reverse, so AI
  karts drove backwards over the finish after finishing (laps 3→2).
  Brake now decelerates to 0; reverse only when holding brake at a stop.
  AI coasts (no brake) after finishing.
- **Selftest GREEN**: `./build/nitro-kart --selftest` →
  `finished: 4/4 karts in 156.3 s`, laps 3/3/3/3, best laps
  44.88/45.60/47.38/51.08 s, all invariants pass, exit 0.
- **nix build GREEN**: `nix build --no-write-lock-file` →
  `result/bin/nitro-kart` (199 KB, self-contained).

(next entries appended as work proceeds)