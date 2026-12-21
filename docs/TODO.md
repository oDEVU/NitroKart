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
- [x] Second track? (stretch) — DONE, ×4 (v3 B1): four circuits + picker

## P3 — v3 finishing pass (playtest-3 + INSPIRATION.md targets)

- [x] A-series playtest-3 fixes: memory growth (per-frame command pool
      reset), audio feed pacing, steer scrub, bounce collisions, camera
      speed-feel (closer + dynamic FOV), NFS rubber band ±30% both
      directions, spatial SSAO (32 samples, range-check, gamma)
- [x] B1: four track layouts + title-screen course picker
- [x] B2: menu picker (course / kart / laps rows, highlight + blurb)
- [x] B3: audio additions (collision bump, continuous drift screech,
      engine hum wired, whoosh decay fix) + role-based AI with seeded
      bounded mistakes + proximity avoidance
- [x] B4: four kart classes (stat tradeoffs, player picks, rivals take
      the other three)
- [x] B5: lap-count option (3 / 5 / 7)
- [x] B6: docs (DECISIONS 29-39, PROGRESS v3 entries, README refresh,
      TODO sweep)
- [ ] C-gates: selftest ×2 / validate 0 errors / 300 s soak (fps+RSS
      flat) / screenshots pixel-verified / FF-merge v3 -> main

## Deferred (deliberate, see DECISIONS.md)

- Temporal AO (motion-bits reprojection) — overkill for stylized;
  spatial SSAO shipped instead (user-approved look)
- Best-lap persistence / style score / time-trial mode (B5 candidates
  cut for scope; laps option chosen instead)
- True monospace/tabular HUD digits (font is a fixed 8x8 bitmap grid —
  digits are already tabular-width by construction)

## Done log

(see PROGRESS.md for the detailed chronological log)