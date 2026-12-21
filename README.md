# NITRO KART

A Mario-Kart-style 3D kart racing game written in **C++20** with **Vulkan**
for rendering and **SDL3** for windowing/input. Built to run on Linux
(NixOS-friendly via the project flake).

![style](docs/screenshot.png)

## Features

- Full 3D rendered track (procedurally generated circuit with curbs,
  boost pads, item boxes and a start/finish banner)
- **Real 3D models** (CC0): the four karts use the "Racing Kart" model
  (paint colour from the material mapping, dark tires + steel hub caps
  found by baked wheel-zone position); scenery uses Kenney's 3D Nature
  Pack (trees, rocks, grass tufts, plants) — embedded at build time,
  sources + licenses in `assets/README.md`
- **Rolling terrain with elevation**: the ground is a smooth grid with
  clearly visible hills; the racing corridor rides the road's own
  elevation profile (climbs and crests up to ~3.6 m) on a plateau that
  blends into full rolling hills, and scenery (bigger trees, rocks, lush
  trackside grass) is planted on the terrain height
- **Stylized "toon-lite" graphics** (no shadows, no raytracing):
  cel-shaded lighting with soft-edged bands, comic-book halftone dots in
  shadows, fresnel rim light on paint/chrome, distance fog, screen-space
  **ambient occlusion** — finished by a post-process chain: bright-pass
  **bloom**, separable blur and a composite that adds saturation + a
  screen-space vignette
- Vivid "cartoon sunny" palette (karts, grass, asphalt, curbs, sky)
- Arcade kart physics: a real force/impulse rigid-body core — velocity
  vector accelerated by engine/brake/tire-grip/drag forces, speed-
  sensitive steering, Shift-button drift whose outward slide emerges
  from reduced grip + centrifugal inertia (charges a staged mini-turbo),
  impulse-based kart collisions (momentum-conserving bumps), off-road
  slowdown, respawn
- 3 AI opponents that follow the racing line with skill-based rubber banding
- 3-lap races with countdown, lap/position HUD, race timer, standings and
  a results screen
- Chase camera + orbiting title-screen camera
- Gradient sky with sun glow, distance fog, fake shadows
- HUD: speedometer, lap counter, position, timer, drift-charge meter,
  minimap, message popups
- Item boxes with random items (boost / mega boost / boo)
- Procedurally synthesized audio (engine hum, beeps, boost whoosh, fanfare)
- Headless self-test mode (`--selftest`) that simulates full races and
  validates the game logic without a GPU

## Build & Run

### With the project flake (recommended)

```sh
nix develop            # enter the devshell (clang, cmake, ninja, glslang, sdl3, vulkan)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
./build/nitro-kart
```

or just:

```sh
./run.sh               # builds if needed, then runs (auto-enters devshell)
nix run                # build+run via the flake app
```

### Without nix

Any environment with clang/gcc (C++20), cmake, ninja, Vulkan headers+loader,
SDL3 and `glslangValidator` works. Point CMake at them if needed.

## Controls

| Key | Action |
|-----|--------|
| `W` / `↑` | Accelerate |
| `S` / `↓` | Brake / reverse |
| `A` `D` / `←` `→` | Steer |
| `Shift` + steer at speed | Drift: slide outward, charge mini-turbo, release for boost |
| `Enter` | Start race / restart / menu |
| `Esc` | Pause (in pause: resume / restart / quit) |
| `R` | Restart race |
| `M` | Mute/unmute |

## CLI flags

```
--selftest          run headless logic simulation (no GPU needed) and exit
--auto              player kart is driven by the AI (for testing/demo)
--seconds N         with --auto: exit after N simulated seconds
--validate          enable Vulkan validation layers
--dump-post         DEBUG: one-shot readback of the post-chain images
                    (AO/depth/scene) to raw files for offline pixel
                    analysis (--dump-dir DIR, default /tmp/opencode/dump)
--width W --height H  window size (default 1280x720)
```

## Project layout

```
src/
  main.cpp            entry point, CLI parsing, main loop
  math/math.hpp       vec/mat/quaternion math (header-only)
  engine/
    vulkan_context.*  instance/device/swapchain/queues/sync/pipelines
    renderer.*        high-level draw API (sky/mesh/hud), uniform ring
    mesh.*            mesh builder (boxes, cylinders, cones, quads)
    font.*            8x8 bitmap font atlas + HUD text batcher
    audio.*           SDL3 procedural audio synthesis
  game/
    track.*           circuit definition, spline, world mesh, pads/items
    kart.*            kart state + race bookkeeping
    physics.hpp       force/impulse rigid-body core (header-only)
    ai.*              AI driver
    race.*            race state machine (countdown/laps/standings/results)
    game.*            top-level game loop, states, input, HUD drawing
docs/
  PLAN.md PROGRESS.md DECISIONS.md TODO.md screenshot.png
assets/               CC0 3D models (kart + nature pack) + source/license notes
shaders/              scene / sky / hud + post chain: ssao, bright, blur,
                      composite (GLSL -> SPIR-V at build time)
tools/spv2h.cjs       SPIR-V -> C header generator
tools/obj2h.cjs       OBJ(+MTL) -> embedded C header generator (models)
```

## Ran on

Developed, playtested and benchmarked on:

- **CPU**: AMD Ryzen 5 7600 (6 cores / 12 threads)
- **RAM**: 32 GB
- **GPU**: AMD Radeon **RX 7800 XT (16 GB VRAM)** — the game ran on this
  16 GB card (Mesa/RADV), ~75 fps at 1280×720 with validation layers on.
  The machine also carries an AMD integrated GPU (Raphael-class).
- **OS**: NixOS (flake devshell; see `flake.nix`)

The whole scene (terrain, scenery, karts, HUD) fits in well under 100 MB
of GPU memory — the 16 GB card runs it with miles of headroom.

## Credits & authorship

This project was built **end-to-end by an AI coding agent** — all code
is agent-written (track spline, kart physics, AI, race states, HUD,
procedural audio, engine):

- **Agent**: an OpenCode session on a NixOS workstation, powered by the
  **Qwen4-35B-A3B** model (Strata, local inference). Git commits are
  authored as `nk-agent <nk@local>`.
- **Scope**: architecture (flake/CMake/toolchain), engine (Vulkan
  context, renderer, mesh builder, font atlas, procedural audio), game
  (track spline, kart physics, AI, race states, HUD), debugging
  (startup segfaults, sync bugs, a validation-layer campaign, and the
  OpenGL→Vulkan coordinate-system fixes), documentation and this file.
- **Human role**: project direction, feature requests and playtesting —
  playtesting caught the upside-down scene, the missing ground, the
  start-area grandstands and the backwards-driving kart model; all fixed
  the same day.

**External assets** (all CC0 — details in `assets/README.md`):

- *Racing Kart* by Keith (Fertile Soil Productions), OpenGameArt — the
  four kart models.
- *3D Nature Pack* by Kenney (www.kenney.nl), OpenGameArt — trees, rocks,
  grass tufts and plants. (Kenney: "Credit Kenney or www.kenney.nl would
  be nice but is not mandatory" — credited anyway.)

See `docs/` for the design plan, progress log and decision record.