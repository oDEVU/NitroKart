# NITRO KART

A Mario-Kart-style 3D kart racing game written in **C++20** with **Vulkan**
for rendering and **SDL3** for windowing/input. Built to run on Linux
(NixOS-friendly via the project flake).

![style](docs/screenshot.png)

## Features

- Full 3D rendered track (procedurally generated circuit with curbs,
  boost pads, item boxes, trees, rocks and a start/finish banner)
- Arcade kart physics: acceleration, braking, reverse, speed-sensitive
  steering, drift-charging mini-turbo, off-road slowdown, respawn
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
| Hold `S` while steering at speed | Charge drift boost (release `S` for mini-turbo) |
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
    kart.*            kart state + arcade physics
    ai.*              AI driver
    race.*            race state machine (countdown/laps/standings/results)
    game.*            top-level game loop, states, input, HUD drawing
docs/
  PLAN.md PROGRESS.md DECISIONS.md TODO.md README.md
shaders/              scene / sky / hud (GLSL -> SPIR-V at build time)
tools/spv2h.cjs       SPIR-V -> C header generator
```

## Credits & authorship

This project was built **end-to-end by an AI coding agent** — no
human-written code and no external assets (track, karts, scenery, HUD
font and audio are all generated in code):

- **Agent**: an OpenCode session on a NixOS workstation, powered by the
  **Qwen4-35B-A3B** model (Strata, local inference). Git commits are
  authored as `nk-agent <nk@local>`.
- **Scope**: architecture (flake/CMake/toolchain), engine (Vulkan
  context, renderer, mesh builder, font atlas, procedural audio), game
  (track spline, kart physics, AI, race states, HUD), debugging
  (startup segfaults, sync bugs, a validation-layer campaign, and the
  OpenGL→Vulkan coordinate-system fixes), documentation and this file.
- **Human role**: project direction, feature requests and playtesting —
  playtesting caught the upside-down scene, the missing ground and the
  start-area grandstands; all fixed the same day.

See `docs/` for the design plan, progress log and decision record.