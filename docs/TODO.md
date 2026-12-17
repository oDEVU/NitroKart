# TODO — NITRO KART

## P0 — playable race (must have tonight)

- [x] Project skeleton: flake, CMake, docs, font data, spv2h tool
- [ ] Math library (vec2/3/4, mat4, helpers) + compile check
- [ ] Shaders: scene (lighting+fog), sky (gradient+sun), hud (atlas)
- [ ] VulkanContext: instance/device/swapchain/renderpass/pipelines/sync
- [ ] Renderer: sky/mesh/hud draw API, UBO ring, font atlas upload
- [ ] Track: spline circuit, road+curb+pad+startline+scenery meshes,
      progress mapping, boost pads, item boxes
- [ ] Kart physics + 4 colored kart meshes
- [ ] AI drivers
- [ ] Race: countdown, laps, standings, finish, results
- [ ] HUD: speed/lap/position/time/charge meter/messages
- [ ] Chase camera + menu orbit camera
- [ ] Menu/pause/results states, input handling, restart
- [ ] --selftest headless race simulation (green)
- [ ] Build clean with -Wall -Wextra; run on real GPU; screenshot proof

## P1 — game feel

- [ ] Sky gradient + sun glow + fog color match
- [ ] Fake shadows under karts
- [ ] Kart-kart collisions
- [ ] Off-road respawn
- [ ] Minimap (track outline + kart dots)
- [ ] Boost pad visual pulse? (static ok)
- [ ] Window resize handling (swapchain recreate)
- [ ] --auto smoke mode + --seconds

## P2 — polish

- [ ] Audio: engine hum, countdown beeps, boost whoosh, pickup blip, fanfare
- [ ] Item boxes visual + respawn + effects (BOOST/MEGA/BOO)
- [ ] Results screen polish (times, best lap)
- [ ] README screenshots
- [ ] nix run app verified
- [ ] Second track? (stretch)

## Done log

(see PROGRESS.md for the detailed chronological log)