# TODO — NITRO KART

## P0 — playable race (must have tonight)

- [x] Project skeleton: flake, CMake, docs, font data, spv2h tool
- [x] Math library (vec2/3/4, mat4, helpers) + compile check
- [x] Shaders: scene (lighting+fog), sky (gradient+sun), hud (atlas)
- [x] VulkanContext: instance/device/swapchain/renderpass/pipelines/sync
- [x] Renderer: sky/mesh/hud draw API, UBO ring, font atlas upload
- [x] Track: spline circuit, road+curb+pad+startline+scenery meshes,
      progress mapping, boost pads, item boxes
- [x] Kart physics + 4 colored kart meshes
- [x] AI drivers
- [x] Race: countdown, laps, standings, finish, results
- [x] HUD: speed/lap/position/time/charge meter/messages
- [x] Chase camera + menu orbit camera
- [x] Menu/pause/results states, input handling, restart
- [x] --selftest headless race simulation (green: 4/4 karts, 3 laps, 156 s)
- [x] Build clean with -Wall -Wextra; run on real GPU; screenshot proof
      (GPU run green at ~74 fps; `--validate` = 0 errors; screenshot in
      docs/screenshot.png)

## P1 — game feel

- [x] Sky gradient + sun glow + fog color match
- [x] Fake shadows under karts
- [x] Kart-kart collisions
- [x] Off-road respawn
- [x] Minimap (track outline + kart dots)
- [ ] Boost pad visual pulse? (static ok)
- [x] Window resize handling (swapchain recreate)
- [x] --auto smoke mode + --seconds

## P2 — polish

- [x] Audio: engine hum, countdown beeps, boost whoosh, pickup blip, fanfare
- [x] Item boxes visual + respawn + effects (BOOST/MEGA/BOO)
- [x] Results screen polish (times, best lap)
- [x] README screenshots (docs/screenshot.png referenced)
- [ ] nix run app verified
- [ ] Second track? (stretch)

## Done log

(see PROGRESS.md for the detailed chronological log)