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
- **Hang #1 fixed (frame 0)**: in-flight fences were created unsignaled,
  so the first `vkWaitForFences` deadlocked. Fences now pre-signaled at
  creation, `vkResetFences` after each wait (submitting with an
  already-signaled fence is illegal). Game renders and exits 0.
- **Validation campaign (with `--validate`)**: went 111 errors → 4 → 0:
  - shared command pool reset invalidated the *other* in-flight frame's
    command buffer (VUID-00040) → **per-frame command pools**
    (`cmdPools_[kMaxFramesInFlight]`).
  - render pass was begun but never ended → `vkQueuePresentKHR` got a
    COLOR_ATTACHMENT image and `vkEndCommandBuffer` was illegal →
    `vkCmdEndRenderPass` in `endFrame` (finalLayout PRESENT_SRC now
    applies).
  - HUD was drawn *after* `endFrame` (recorded into an ended command
    buffer) → HUD quads are now built (`buildHud()`) and drawn **inside**
    the render pass in `renderScene()` before `endFrame`.
  - `drawSky()` bound a null vertex buffer; the sky is a vertexless
    fullscreen triangle (`gl_VertexIndex`) → bind removed.
  - SPIR-V 1.5 modules need Vulkan 1.2 → instance/version + device
    selection require `apiVersion >= 1.2`.
  - `renderFinishedSem_` re-signaled before the prior present consumed
    it (VUID-00067) → `vkQueueWaitIdle(presentQ_)` in `beginFrame`
    (doubles as a vsync-style throttle).
  - `shutdown()` leaked framebuffers (never destroyed `framebuffers_`)
    → now calls `destroySwapchain()`.
- **Validation CLEAN**: `--validate --auto` run → **0 validation
  errors**, exit 0. (`/tmp/opencode/validate7.log`)
- **FPS evidence**: `--auto --seconds 10` prints `[game] 74.6 fps`
  steady-state (FPS counter added: once-per-second stdout readout).
  The present-wait fix did not hurt frame rate.
- **nix build re-GREEN + verified**: `result/bin/nitro-kart --selftest`
  PASS (4/4 karts, 3 laps, 156.3 s) and `--auto --seconds 8` runs at
  ~74 fps, exit 0. Commit `1705d72`.
- **Screenshot proof**: `grim` captures of a live `--auto` race
  (menu shot vs race shot differ by 71 k sampled pixels → animated
  scene). Game window located at screen x[1106..2938] y[490..1492];
  race frame cropped to 1280×720 and saved as
  `docs/screenshot.png` (pixel stats: 49% sky-color, mean brightness
  117/255, 65 distinct color buckets → real rendered content, not a
  blank frame). Analysis scripts: `/tmp/opencode/pngstat.py`,
  `pngbbox.py`, `pngdiff.py`, `pngcrop.py`.

(next entries appended as work proceeds)

## 2026-12-17 — FINAL VERIFICATION (ready to play)

- Fresh `rm -rf build result && nix build` → green; artifact verified.
- `result/bin/nitro-kart --selftest` → PASS (4/4 karts, 3 laps, 156.3 s).
- Interactive run (menu, no --auto): renders, ~75 fps, exit 0.
- `./run.sh --auto --seconds 6`: builds + runs + exits 0.
- Git tree clean at commit `97e0a7f`.
- **To play tomorrow**: `cd kart-vulkan && ./run.sh` (or `nix run`).
  Controls: W/↑ accel, S/↓ brake (hold while steering = drift charge,
  release = mini-turbo), A/D steer, Enter start, Esc pause, R restart,
  M mute.

## 2026-12-20 — user playtest: axis fix, ground, start cleanup, speed cap

User ran the build: UI + physics felt right, but the 3D scene had the
"up" axis reversed. Root-caused by math (no guessing):

- **`Mat4::operator*` was transposed** — computed `Aᵀ·B` instead of `A·B`
  (column-major indexing slip), so every `viewProj`/model chain was
  wrong. Fixed to the true product.
- **Projection was GL-style**: `m[5] = +f` maps world-up to clip +y, but
  Vulkan clip/NDC +y is the BOTTOM of the screen (framebuffer origin is
  top-left) → the whole scene rendered upside down. Fixed: `m[5] = -f`
  (Vulkan-native). Depth row kept GL-style [-1,1]: the viewport
  (minDepth 0, maxDepth 1) remaps it to framebuffer depth [0,1].
- **Backface culling** — pinned down by user playtest: with the flipped
  projection, `VK_FRONT_FACE_CLOCKWISE` culled every road/curb quad
  ("no ground at all"); `COUNTER_CLOCKWISE` makes outward faces front.
  Vulkan decides front/back by signed area in framebuffer coordinates
  (y-down) — opposite sign convention to OpenGL.
- **Sky rays**: fullscreen-triangle UVs spanned [0,2] with the
  horizontal/vertical tan spread swapped; rays needed a Y flip to match
  the corrected projection. Fixed (sky.vert/sky.frag).
- **HUD pixel→NDC**: `px2ny` inverted y the GL way; in Vulkan pixel y=0
  is the TOP = clip −1, so no inversion. Fixed (font.hpp).
- Removed all temporary `NK_*` diagnostic env hooks; kept the new
  headless mesh-sanitizer in `--selftest`.

Same playtest feedback, second round:

- **Ground plane added**: v1 had no grass/ground at all (the track
  floated on sky colour). One big grass quad, 2 cm below road/curbs/pads
  (no z-fighting), sized so fog blends its edge into the horizon colour.
  Track bounding box hoisted out of the scenery block for it.
- **Grandstands removed**: the 52 m purple/green slabs at s=±25
  straddled the start line and read as confusing walls in the start view
  ("purple geometry at 30–45° blocking car view"). Start area is now
  checkered line + banner + karts; scenery = grass + trees + rocks.
- **Speed cap 26 → 150 km/h** (user request): `maxSpeed = 150/3.6 ≈
  41.67 m/s` in `Race::reset` AND the `Kart` struct default — the
  headless selftest constructs karts from the default, so the two must
  stay in sync (identical lap times on the first attempt caught the
  divergence). Selftest speed invariant raised 40 → 65 m/s (boost top =
  57.5 m/s). Boost remains an overshoot on top (×1.38), per arcade
  convention.

Evidence: `--selftest` PASS (4/4 karts in 99.2 s at 150 km/h; mesh scan
clean); `--validate --auto` clean (~74 fps); screenshot stats — top 40%
mean (113,155,219) sky-blue / bottom 40% (42,47,41) ground-dark →
upright frame; user visual confirmation ("looks cool").