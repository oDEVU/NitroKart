# DECISIONS — NITRO KART

Design decisions and rationale (append-only).

## 2026-12-17 — Project bootstrap

1. **Stack: C++20 + Vulkan + SDL3.** Vulkan was requested explicitly.
   SDL3 (nixpkgs 3.4.10 available) handles window/input/audio cleanly and
   has first-class Vulkan surface support (`SDL_Vulkan_CreateSurface`).
2. **Build: CMake + Ninja, clang.** Matches the user's devshell-cpp tooling
   (clang/cmake/ninja) and keeps shader compilation scripted in CMake.
3. **Own flake.nix in the project** (not modifying the user's nix-config):
   devshell with exactly the needed deps (glslang included — the user's
   devshell-cpp lacks it), plus a `packages.default` derivation so
   `nix run` works out of the box.
4. **Shaders: GLSL 450 → SPIR-V at build time** via glslangValidator,
   embedded into the binary as C arrays (tools/spv2h.cjs). No runtime
   file dependencies, no shader cache issues.
5. **Font: public-domain 8x8 bitmap font** (dhepper/font8x8, VGA lineage),
   baked into a GPU atlas at startup, rendered with alpha-test (no blend
   state needed). Chunky-retro look fits an arcade kart game.
   (SDL3_ttf exists in nixpkgs as `sdl3-ttf` but adds a runtime font-file
   dependency; revisit only if time permits.)
6. **No external assets at all**: track, karts, scenery, HUD, audio are all
   generated procedurally in code. The repo is self-contained and the game
   can't break due to missing assets.
7. **Flat track** (no elevation) for v1: elevation complicates physics,
   camera and respawn. Visual interest comes from layout + scenery instead.
8. **Lap counting via continuous progress `s`** along the centerline with
   wrap detection, instead of checkpoint gates: simpler, robust, and
   naturally prevents backtracking exploits (progress decreases → lap--).
9. **Items auto-use on pickup** (Mario-Kart purists would let players hold
   them, but auto-use keeps the AI and player logic identical and the
   gameplay lively). Documented as a simplification.
10. **Drift = hold brake + steer at speed** charges a mini-turbo, released
    on brake. Simplified from Mario Kart's hop-and-drift, but preserves
    the risk/reward feel. Charge levels shown on a HUD meter.
11. **Testability first**: game logic (track/kart/ai/race) is pure C++
    without SDL/Vulkan includes → `--selftest` simulates whole races
    headlessly on any machine. `--auto` lets the AI drive the player kart
    for smoke-running the real game on a machine with a display.
12. **One merged static VBO for all world geometry** (~1 draw call) and a
    single dynamic HUD VBO per frame: keeps the frame trivially fast and
    the renderer simple.

## 2026-12-20 — Vulkan coordinate conventions + playtest fixes

1. **One convention everywhere: Vulkan-native.** Clip/NDC +y points DOWN
   in Vulkan (framebuffer origin top-left), so `perspective()` negates
   the Y scale (`m[5] = -f`): world up → clip −y → screen top. Sky ray
   reconstruction and HUD pixel→NDC mapping follow the same convention —
   no per-stage compensation hacks.
2. **Why not flip the viewport instead** (negative height,
   VK_KHR_maintenance1): it keeps GL conventions, but then every stage
   touching clip space (sky rays, HUD NDC, mesh winding) needs its own
   flip. One consistent convention is cleaner and shader-portable.
3. **Depth keeps GL-style NDC [-1,1]**: viewport minDepth/maxDepth (0..1)
   remaps it to framebuffer depth [0,1]. Proven in this codebase, full
   precision, no spec surprises.
4. **Front face = COUNTER_CLOCKWISE**: meshes are built CCW-from-outside
   in a y-up world (normal = (b−a)×(c−a)). Vulkan classifies front/back
   by signed area in framebuffer coords (y-down) — opposite sign
   convention to OpenGL, so the enum names mislead. Empirically pinned
   by playtest: CW culled all road quads; CCW renders them.
5. **Ground plane over floating track**: v1 had no ground; playtest
   wanted grass. Single quad 2 cm below the road (no z-fighting), sized
   so fog hides its edge.
6. **Grandstands removed**: 52 m slabs straddling the start line read as
   confusing walls in the start view. Start area = checkers + banner +
   karts. Re-add as tiered stands away from the start if ever wanted.
7. **Speed cap 150 km/h** (user): `maxSpeed = 150/3.6` in both
   `Race::reset` and the `Kart` struct default — the headless selftest
   constructs karts from the default, so the two must stay in sync
   (caught by identical lap times on the first attempt). Boost remains
   an overshoot on top (×1.38), per arcade convention.