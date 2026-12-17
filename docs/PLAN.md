# PLAN — NITRO KART

Goal: a polished, playable Mario-Kart-like 3D racing game in C++20 + Vulkan,
ready to play by tomorrow morning. Autonomous build, progress tracked here.

## Architecture

```
main.cpp
  └── Game (game/game.cpp)
        ├── Window+Input   (SDL3, engine/window in main)
        ├── VulkanContext  (engine/vulkan_context.cpp)
        │     instance → device → swapchain → renderpass → pipelines
        │     descriptor sets (scene UBO ring, HUD sampler), sync objects
        ├── Renderer       (engine/renderer.cpp)
        │     beginFrame/drawSky/drawMesh/drawHud/endFrame
        ├── Track          (game/track.cpp)
        │     control points → Catmull-Rom closed spline → centerline
        │     road/curb/pad/start-line/scenery meshes (static VBOs)
        │     progress mapping (s ↔ position), boost pads, item boxes
        ├── Race           (game/race.cpp)
        │     states: Menu → Countdown → Racing → Finished
        │     karts[], standings, lap logic, timers, messages
        ├── Kart           (game/kart.cpp)
        │     pos/yaw/speed, throttle/steer, drift charge, boost,
        │     off-road, respawn, collisions
        ├── AI             (game/ai.cpp)
        │     waypoint lookahead steering + skill rubber band
        ├── HUD            (game/game.cpp + engine/font.cpp)
        │     text via 8x8 font atlas, bars, minimap, popups
        └── Audio          (engine/audio.cpp)
              SDL3 callback synth: engine hum, beeps, whoosh, fanfare
```

## Rendering design

- Two graphics pipelines + one fullscreen sky pass:
  - **scene**: vertex = pos(3f)+color(4f)+normal(3f); UBO (camera matrices,
    light, fog) + push constants (model mat4 + tint vec4); directional light,
    exp2 fog, backface culling, depth test.
  - **hud**: pixel-space quads (NDC computed on CPU), font atlas sampler
    (R8, nearest, alpha-test discard), solid cell for bars/lines/minimap.
  - **sky**: fullscreen triangle, gradient + sun glow, drawn first.
- Swapchain: B8G8R8A8 unorm, present FIFO, 2 frames in flight, dynamic
  viewport/scissor, swapchain recreation on resize/suboptimal.
- All static world geometry merged into ONE vertex buffer → 1 draw call.
  Karts: 4 colored meshes (per-player tint), drawn with model matrices.
  HUD: one dynamic vertex buffer, rebuilt per frame → 1 draw call.
  Total ≈ 7 draw calls/frame.

## Game design

- Track: closed circuit ~1 km, flat, mixed straights/chicanes/hairpin,
  3 boost pads, 3 item boxes, trees+rocks scenery, checkered start line.
- Race: 4 karts (player + 3 AI), 3 laps. Progress-based lap counting
  (continuous s along centerline, wrap detection), standings by
  (laps, progress). Countdown 3-2-1-GO. Results screen on player finish.
- Physics (arcade): scalar speed along heading; accel/brake/reverse;
  steer rate scales with speed; off-road (< halfwidth+margin) slows;
  beyond respawn distance → teleport to centerline; drift charge while
  braking+steering → mini-turbo on release; boost pads & items add boost;
  sphere collisions between karts.
- AI: lookahead target on centerline + lateral wobble; steer toward target;
  brake for sharp corners at high speed; skill multiplier + rubber band.
- Items (auto-use on pickup): BOOST (1.2 s), MEGA (2.5 s), BOO (others
  slowed 3 s). Boxes respawn after 5 s.
- Camera: chase cam (smoothed), orbit cam on menu.

## Milestones (evidence required for each)

- [x] M0 skeleton: flake, cmake, docs, font data, math lib
- [ ] M1 window + Vulkan context + clear color (screenshot proof)
- [ ] M2 track renders with camera (screenshot proof)
- [ ] M3 drivable kart + HUD + countdown (screenshot proof)
- [ ] M4 full race: AI, laps, standings, results (selftest + screenshot)
- [ ] M5 polish: sky/fog/scenery/boost pads/items/minimap/audio
- [ ] M6 verification: selftest green, --auto smoke run, screenshots, docs

## Risks & mitigations

- Vulkan API errors → validation layers (`--validate`), careful ordering.
- SDL3 API drift → compile early against nixpkgs sdl3 3.4.
- Winding/culling bugs → visual check via screenshots (grim).
- Time pressure → strict priority P0 (drivable race) before P1/P2.