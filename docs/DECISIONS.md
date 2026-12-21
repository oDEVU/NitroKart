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

## 2026-12-20 — content pass: models, effects, terrain

8. **Models embedded, not loaded at runtime.** The repo's principle has
   been "no external assets"; real CC0 models are converted to C headers
   at build time (`tools/obj2h.cjs`, Node — same toolchain/sandbox as
   spv2h.cjs). Keeps the build hermetic, the selftest headless, and the
   game a single binary. Source OBJ/MTL files stay in `assets/` (tracked
   in git — nix's flake source copy only includes tracked files) with
   full source/license provenance in `assets/README.md`.
9. **Per-kart colour via material mapping, not tinting.** The kart model
   has 5 MTL materials; `buildKartMesh` maps them by name (body paint →
   kart colour, wheels → dark rubber, chassis → steel, accent → model
   blue) with per-material fresnel coefficients. A whole-mesh tint
   uniform would colour the tires too.
10. **`mat` as a 4th vertex attribute (40 → 44-byte Vertex).** Fresnel
    needs a per-material strength; a dedicated float attribute is honest
    and cheap (one more VkVertexInputAttributeDescription). Alternatives
    rejected: packing into color.w (alpha is conceptually taken; fragile)
    or a second material uniform per draw (karts already share one
    pipeline; per-draw uniforms would need pipeline variants).
11. **Vignette in screen space via a `screen` UBO vec4.** The SceneUBO's
    `timePad.w` was free, but deriving resolution from tan-fov ratios was
    opaque; an explicit width/height vec4 (176 → 192 bytes, assert
    updated) is clearer. Applied in both scene and sky shaders so corners
    darken consistently.
12. **Terrain: flat corridor, rolling outskirts.** Elevation only makes
    sense if the racing surface stays level: three sine waves faded by
    smoothstep(distance-to-centerline) — flat inside 11 m, full waves
    past 40 m, −2 cm below the road where they meet (no z-fighting).
    12 m cells + central-difference smooth normals keep the mesh modest
    (~11 k quads) and the hills gentle (≤ ~1.6 m).
13. **Kart model orientation is data, not assumption.** The Racing Kart
    OBJ ships nose-toward −X (the dark material I first read as a rear
    wing is actually front trim). Playtest ("driving backwards XD")
    settled it: `buildKartMesh` bakes a 180° yaw. Lesson: verify mesh
    orientation empirically, not by inference from material names.14. **Bloom with explicit inter-pass barriers; one shared post render
    pass.** The bright pass samples the scene image through a descriptor
    (not as an attachment), and the render-pass-end implicit dependency
    has `dstAccessMask = 0` (checked in the local Vulkan spec copy,
    renderpass.adoc ~l.3945) — so it does not by itself make the writes
    visible to later sampling. Every post pass therefore ends with an
    explicit `vkCmdPipelineBarrier` (COLOR_ATTACHMENT_OUTPUT →
    FRAGMENT_SHADER, COLOR_ATTACHMENT_WRITE → SHADER_READ). Layout-wise,
    three half-res bloom images each get exactly ONE write per frame, so
    a single render pass (initialLayout=UNDEFINED, finalLayout=
    SHADER_READ, loadOp=DONT_CARE) is correct for bright/blurH/blurV
    with zero ping-pong. Glow is widened by 2-texel blur steps at half
    res rather than extra blur iterations. Single offscreen/bloom images
    (not per-frame) are safe because graphics work is serialised by the
    FIFO present + `vkQueueWaitIdle(presentQ_)` in beginFrame — same
    reliance as the existing single depth image.
15. **HUD drawn inside the composite render pass.** After the fullscreen
    triangle, the HUD pipeline is bound in the same pass and drawn on
    top: HUD text lands over the post-processed scene and never blooms
    (no separate pass, no loadOp=LOAD on the swapchain). The HUD
    pipeline is simply recreated against `compositeRenderPass()`.
16. **SSAO deferred; bloom chosen.** User asked for "bloom and/or
    screen-space AO". Bloom is the higher-impact stylized effect and
    needs no extra plumbing; true SSAO needs depth-unproject + normal
    reconstruction wired into the post chain. Deferred and documented
    here rather than half-built.
17. **Terrain amplification is gameplay-safe.** `groundHeight` feeds
    only terrain tessellation and scenery placement; kart physics runs
    on the flat XZ plane (respawn sets `pos.y = 0`). Verified by grep
    before raising amplitudes 0.90/0.50/0.25 → 1.90/1.10/0.55 m and
    tightening the fade corridor (flat ≤ 9 m, full hills by 32 m).
18. **Tree scaling is runtime, not bake-time.** `addModelAt` gained a
    `scale` param (trees 2.0–3.4×, rocks 0.9–1.7×, grass 0.8–1.4×)
    instead of per-model CMake flags: every model bakes base/root at
    y=0, so uniform scaling keeps props planted, and per-instance
    variation reads more natural than one fixed size.
19. **Tire colour is spatial, not material.** The Racing Kart MTL gives
    tires and body paint the SAME material (Grey_-_40), so material-
    only mapping inevitably colours tires like the body. Baked-coord
    analysis found a clean lateral gap (body |z| ≤ 0.37, tires ≥ 0.47,
    Grey_-_80 hubs ≥ 0.46): `buildKartMesh` marks the wheel zone at
    |z| > 0.42 (the 180° flip preserves |z|, so the test runs on baked
    coords pre-flip) → dark matte rubber tires, bright steel hubs,
    painted body. Lesson: when materials collide, separate by geometry.
20. **Vignette lives in the composite; fresnel boosted to bloom.**
    Screen-space effects (vignette, saturation) now apply to scene +
    sky together in one place instead of being duplicated per shader.
    The fresnel rim was raised (`0.50/0.62/0.90 × rim × mat × 0.85`)
    so lit rims cross the bright-pass threshold (0.65) and glow — the
    "visible fresnel" the playtest asked for.
21. **Road elevation is periodic waves along track progress, and physics
    stays 2D.** The playtest called out that the road clipped through the
    hills. `roadY(s)` sums three sine waves in integer cycles per lap
    (3+7+11) so there is no seam jump at the start/finish line; amplitudes
    2.2/1.2/0.5 m keep the max slope ~6.5° (driveable, readable as
    elevation). `centerline.y = roadY` so every track element (road, curbs,
    pads, banner, item boxes) rides it; `groundHeight` follows roadY inside
    the corridor (2 cm below — no trench, no z-fighting) and blends to the
    rolling hills over 18 m. Kart `pos.y = surfaceHeight(progress, lat)` is
    visual only: lap logic, respawn and the AI all keep using 2D XZ
    progress, so nothing gameplay-side changes. Selftest guards: elevation
    range ≤ 5 m, seam jump < 0.05 m, terrain hugs road at s=0.
22. **SSAO: camera-basis reconstruction, depth STORE + SHADER_READ,
    `scene·ao` in the composite.** Supersedes decision 16's deferral — the
    user explicitly asked for it. Depth is unprojected with the camera
    basis (forward/right/up from the view matrix) instead of an inverse
    projection matrix — cheaper and NaN-free by construction; normals come
    from depth gradients. 16-point Fibonacci hemisphere kernel rotated per
    pixel by a position hash (stable across frames — no flicker), occlusion
    by depth comparison with bias + range check (no far-geometry bleeding).
    Guards are written `!(x >= 0.5)` so NaN trips them (plain `<` compares
    are always false for NaN). Plumbing: depth gains SAMPLED usage and the
    scene render pass flips storeOp DONT_CARE → STORE with
    finalLayout SHADER_READ (DONT_CARE does not guarantee readable
    contents afterwards); NEAREST depth sampler (interpolated depth
    corrupts reconstruction). The AO image shares `postRP_` and is written
    once per frame — same single-write pattern as the bloom images.
    Composite becomes `scene·ao + bloom·strength`, so bloom glow stays
    bright while AO darkens crevices.
23. **Palette direction flipped from soft to vivid.** Research (Mario Kart
    World / Crash / F1 Race Stars style references) says kart racers live
    on saturated, bright, high-key palettes under strong sunny daylight —
    "NOT desaturated". v2's "softer = better" was the wrong direction; the
    fix is vivid cartoon color: saturated karts/grass/curbs/pads, sunny
    sky/haze, composite saturation 1.12 → 1.15. Bloom/vignette/halftone/
    cel bands untouched (user likes those).
24. **Track curvature is a measured, guarded property.** The old closing
    turn had a ~0.6 m curvature radius — tighter than the 14 m road could
    follow, so the inner edge folded through itself (visible clipping since
    v1). Found by a 3-point circumradius scan of 2000 Catmull-Rom samples;
    new layout measures 21.9 m min radius. The selftest now fails below
    12 m (halfWidth 7 + curbs 0.7 + margin), so any future layout change
    that folds a corner is caught at test time, not by playtesting.
25. **Drift is a dedicated button with an outward slide, not brake+steer.**
    The old "drift" charged while braking — no slide, binary boost. Now
    Shift (L/R) drifts instead of braking: slide direction locks to the
    steer sign at entry, the kart slides OUTWARD of the turn (ramping to
    ~30% of speed) while steering bites 1.45× harder — nose points sharper
    than the path (Mario-Kart feel). Charge builds to 2.6 s; releasing past
    0.7 s fires a mini-turbo scaled by charge; spin-down cancels without
    cashing. Stage-coloured HUD meter (grey/blue/orange/purple) shows the
    charge. AI karts never drift (lap-time guard held).
26. **Physics: own force/impulse core, not Jolt/Box2D.** The playtest
    called the physics "basic" — correctly: it was kinematic (scalar
    speed stepped along heading, scripted drift slide, positional-
    teleport collisions). Rebound the drift key without touching the
    model. Chosen: a compact own rigid-body core (`physics.hpp`) over
    embedding Jolt/Box2D — zero dependencies (flake stays hermetic),
    deterministic headless selftest, and arcade kart feel needs custom
    grip/slide tuning anyway (a generic engine would fight us). Model:
    velocity VECTOR accelerated by engine/brake/grip/drag forces; tire
    grip = stiff spring-damper on lateral velocity (30 1/s, x0.28
    drifting); centrifugal frame term d(lat)/dt = -yawRate*long makes
    drift slides EMERGENT (velocity lags the rotating nose -> outward
    slide); collisions = impulses (restitution + tangential friction,
    momentum conserved exactly). Vertical stays visual surface-follow:
    the game has no jumps and a suspension spring would lag ~0.9 m above
    the road on the steepest slopes. Selftest pins it: accel+cap,
    emergent outward drift slide, grip bounds, impulse momentum to 1e-4.
27. **SSAO rays must flip Y — post.vert and sky.frag use opposite UV
    conventions.** The "black line in the middle of the screen" was SSAO
    reconstructing mirrored rays: post.vert emits vUV y=0 at the screen
    TOP (Vulkan clip -1 = top), sky.frag's ray code assumes vUV in
    [-1,1] with an explicit flip; ssao.frag copied the ray formula
    without the flip, so screen-down pixels (the road half) reconstructed
    as points ABOVE the camera — garbage normals, speckled dark occlusion
    band. Fix: ndc = (uv.x*2-1, 1-uv.y*2). Lesson: when reusing ray
    construction across shaders, check the UV convention, not just the
    formula. Verified by --dump-post readback: 838 dark pixels in a band
    -> 221 scattered contact shadows, AO mean 0.984.
28. **Terrain follows the road's CHORD function, not sample-quantized
    roadY.** "Terrain clips through the track" had two stacked causes:
    (a) blend bleed — 12 m grid cells straddling the road-plateau blend
    boundary interpolated hill heights (up to ~7 m above roadY) across
    the road footprint; fixed by plateau halfWidth+8 (>= cell*sqrt(2),
    so no footprint-covering cell has an out-of-plateau vertex), 6 m
    cells, 16 m blend. (b) roadY quantization (the dominant one, found
    by the new guard's argmax dump): terrain vertices took
    roadY[nearestIndex] — piecewise CONSTANT per 2.455 m sample — while
    the road ribbon is a continuous chord; a cell straddling a fast
    elevation change (sample 70: 1.061 -> 1.339) landed 0.071 m ABOVE
    the road chord. Fix: groundHeight uses a continuous polyline
    projection (nearest sample refined onto adjacent chords) +
    roadHeightAtS — the plateau IS the road surface's chord function,
    5 cm below (deeper than the road's ~3.4 cm max chord sag). The
    selftest now measures poke-through directly (bilinear terrain vs
    road chord at footprint latitudes): 0.071 m -> 0.0000 m, guard
    <= 1 cm.

## 2026-12-21 — v3 finishing pass: playtest-3 fixes + completion (B1–B6)

Playtest-3 (user replay of the v2 completion build) + the autonomous
finishing pass on branch `v3`. Design targets the user supplied while
playtesting are captured in `docs/INSPIRATION.md` (NFS rubber-banding,
role-based AI lines with mistakes, HUD hierarchy/eye-travel/tabular
numerals, menu pacing) and drive B2/B3 below.

29. **Steer scrub makes braking matter** (playtest-3: "I never need to
    brake"). Tire scrub 20 -> 22 m/s², ramping to full by 16 m/s (was
    25 m/s): at ordinary corner speeds (15–25 m/s) flat-out steering now
    bleeds speed (engine accel 16 < scrub), so brake-or-drift into turns
    is forced. Drift keeps 45% of the scrub — drift stays the fast
    cornering tool. Collision quality in the same fix: restitution
    0.35 -> 0.9, tangential friction 0.25 -> 0.05 — karts rebound off
    each other keeping ~90% of speed instead of collapsing it (playtest:
    "racing games are about speed not slowing down").
30. **Unbounded memory growth was the render path, not audio** (measured,
    not guessed): `/proc/<pid>/smaps_rollup` over 300 s soaks showed
    ~1.5 MB/s RSS growth with fps decay in the tail; A/B bisect (audio
    off / MALLOC_ARENA_MAX=2 / rendering off) isolated it to
    `beginFrame` doing `vkResetCommandPool + vkAllocateCommandBuffers`
    every frame. Fix: pre-allocate each frame-in-flight command buffer
    once at pool creation; `beginFrame` resets in place
    (`vkResetCommandBuffer`). After: RSS flat, menu fps 55 -> 74.6.
    Audio in the same audit: the feed thread slept a fixed 20 ms (~51 k
    samples/s) against a 44.1 k/s drain — the surplus piled up in the
    SDL stream buffer forever; now paced to exactly `kChunk/kRate`.
31. **Speed feel = closer camera + dynamic FOV** (playtest-3 request,
    verbatim: "moving camera closer to kart but increasing fov"). Chase
    perch 9.5/4.6 -> 7.2/3.3 m; FOV 68° base + 16° at top speed,
    exponentially smoothed (3/s) so it never pops. The projection's
    tan(fov/2) is recomputed per frame because the SSAO depth
    linearisation (ubo.timePad.y/z) must match the projection — a
    dynamic FOV silently breaks fixed-FOV depth math otherwise.
32. **Rubber band: ±30%, saturating at 120 m, scaling speed AND accel**
    (playtest-3: "rubber banding not working — AI too slow, I win with
    almost no pressure"; INSPIRATION §1 = user's NFS Black Box
    research). Root causes: AI top speed was 36.7–40 m/s vs player
    41.67, and the old ±20%/220 m band was invisible inside one lap.
    Now the band reacts within ~120 m of gap, scales BOTH top speed and
    acceleration (classic NFS catch-up), and works in both directions
    (trailing karts claw back, leading karts ease off). Base skills
    0.98/0.96/0.94 so AI sit at 94–98% of player pace and the band
    closes the rest. Selftest guard (7) pins BOTH directions
    (skill >1.25 when 200 m behind, <0.75 when ahead) — the band must
    never be one-way. Result: pack finishes within 0.6 s of each other.
33. **AO: high-quality SPATIAL SSAO, temporal reprojection rejected**
    (user: "AO looks correct, leave as is"). The temporal blend
    (A6 experiment) ghosted on moving karts and barely showed AO when
    static; research (jpg "Temporal Reprojection and SAO"; GDC12 Bavoil
    "Stable SSAO in BF3") confirmed proper temporal AO needs
    motion-bits / dangerous-sample handling to avoid ghosting —
    overkill for a stylized kart racer. Reverted the temporal
    experiment; shipped spatial SSAO tuned up instead: 32-sample
    hemisphere kernel (speckle 0.069 -> 0.037), smoothstep range-check
    (kills halo borders), composite gamma 1.6 (standard SSAO "power"
    knob; crevice darkening 1.22% -> 8.92%, open surfaces stay bright).
    32 samples are free at half-res (74.5 fps unchanged).
34. **B1 layouts are generated, not hand-drafted.** Hand-drawn control
    points failed the 12 m curvature guard at the loop closing —
    Catmull-Rom overshoots when the closing segment doesn't meet the
    start's tangent smoothly. Generated instead as Fourier-perturbed
    ellipses with evenly spaced control points (smooth closing by
    construction), rounded to 0.1 m: SUNNY CIRCUIT (1257 m, minR 21.9),
    SUNNY SPEEDWAY (oval, 1007 m, minR 19.9), GRAND PRIX (1420 m,
    minR 44.6), TECH LOOP (1302 m, minR 22.8). All four pass every
    geometry guard and race 4/4 (70–98 s — lap pace scales with length).
    The selftest now validates EVERY layout (geometry + full race sim),
    so future layout edits are caught at test time.
35. **B4 kart classes: mild stat tradeoffs, not a stat matrix.** Four
    archetypes (SPRINT balanced / SPEEDSTER top-speed-slow-launch /
    LAUNCHER quick-off-the-line / HANDLER agile-in-corners), each
    within ~±15% of the balanced baseline — a felt tradeoff, not a
    broken kart; nothing can run away at speed or break the physics
    invariants. The player picks one on the title screen; the three AI
    rivals take the OTHER three, so the field always spans all four
    with distinct vivid paints (the v2 palette lives in the table).
    Class 0 (SPRINT) equals the Kart defaults, so headless selftest
    physics scenarios stay byte-identical. AI pace stays
    controller-managed (rubber band); the class only sets the chassis.
36. **B5 laps are runtime (3/5/7), karts stay constexpr.** `Race::laps`
    is a menu-selectable field; `kKarts` stays `constexpr` because
    array sizes (karts[4], kartMesh_[4]) need it at compile time. The
    selftest simulates 3-lap races on every layout; the finishability
    guard (400 s budget) scales with lap count by construction.
37. **B2 menu: three scannable rows, not a settings maze** (INSPIRATION
    §3.3: "scannable mode cards … input-first navigation"). COURSE /
    KART / LAPS rows; up/down selects, left/right cycles (wrapping);
    the selected row is highlighted gold with a "< >" hint and a punchy
    blurb line (circuit length / class description). Enter races from
    anywhere. A course change rebuilds track + world mesh + camera
    bounds on the spot (menu-only — the track is fixed once racing
    starts).
38. **B3 audio: continuous screech, player-only bumps, and two latent
    bugs fixed.** Drift screech is a CONTINUOUS layer (intensity from
    player drift slip), not a one-shot: drifts last seconds and a burst
    would cut off mid-slide. Collision bump fires only for significant
    PLAYER-involved contacts (touching + approaching > 5 m/s) —
    AI-vs-AI bumps stay silent (visible rebound; spam otherwise).
    Two bugs found in the audio inventory: `setEngine` was never
    called (engine hum sat at idle for all of v2/v3 — now wired per
    frame, normalized to the player's OWN class top speed), and the
    boost whoosh decayed 0.965/SAMPLE (~3 ms = an inaudible click;
    now 0.9995/sample ≈ 0.2 s audible tail). The event latch also
    dropped any tone queued during a whoosh — layers are now
    independent.
39. **B3 AI: roles shape the LINE, never the skill.** COMET=AGGRESSIVE
    (brakes late, commits hard, seeded brake-miss windows),
    BLITZ=STEADY (tidy baseline), VOLT=ERRATIC (seeded wobble
    spikes — over-committing the line then recovering). Mistakes are
    seeded, bounded and transient (ERRATIC: ≤3.2 m line spike over
    1.2 s on a 4–9 s cycle; AGGRESSIVE: ≤0.9 s brake misses on a 7–14 s
    cycle) — tire scrub and the steer controller still recover the kart,
    and the selftest races the ROLE set on all four layouts so the
    invariants cover mistake behavior. Simple avoidance biases the
    lookahead target ±3 m away from a nearby kart in track frame
    (INSPIRATION §2: "bias the target away … rather than reading
    physics"). Crucially, roles/mistakes never touch `k.skill` — the
    rubber-band contract (guard 7) is untouched.
40. **Game-UI design pass (user-directed): semi-transparent slanted
    panels.** Research-backed system: panels are scrims, not solid boxes
    — fill alpha 0.60 / edge 0.85 so white text keeps contrast over both
    brightest sky and darkest ground; ONE accent color (gold) = selection
    only; text hierarchy by tonal steps (white -> silver -> dim); panels
    slanted (trapezoids leaning toward screen corners in the race HUD,
    italic parallelograms in menus/modals — the racing-game shape
    language); content vertically CENTERED in each panel's inner box
    (ink height = 8*scale, stacks centered, not stacked from top pad);
    all panel content inset clear of slanted borders (glyphs were sitting
    ON the border). HUD pipeline gains alpha blending (SRC_ALPHA /
    ONE_MINUS_SRC_ALPHA) — HUD-only, post passes stay unblended — and
    its blend attachment writes RGB ONLY: blended HUD alpha (<1) made the
    compositor show the desktop wallpaper THROUGH the window; the
    swapchain must stay fully opaque, blending happens inside the window
    over the game scene. Minimap re-built as track ribbon + gold
    start/finish tick + outlined kart dots (shape redundancy: outline
    carries identity even if a hue washes out).
