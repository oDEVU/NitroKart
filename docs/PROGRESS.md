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

## 2026-12-20 — content pass: real models, stylized effects, terrain

Branch `content-pass` (user request: real CC0 models, stylized graphics
effects, simple ground elevation, hardware note in README).

**Models (all CC0, embedded at build time):**

- Kart: "Racing Kart" (Keith / Fertile Soil Productions, OpenGameArt) —
  5,836 tris, 5 MTL materials. `tools/obj2h.cjs` (new, Node — same
  sandbox pattern as spv2h.cjs) converts OBJ+MTL to an embedded C header
  at 0.55 scale, wheels anchored at y=0. `Track::buildKartMesh` maps
  materials to per-kart colours (body → kart colour, wheels → dark
  rubber, chassis → steel, accent → model blue) and bakes a 180° yaw —
  the model ships nose-toward -X; playtest caught "karts driving
  backwards XD".
- Scenery: Kenney 3D Nature Pack (CC0, license text vendored) — Tree_01/
  02, Rock_1/3, Tall_Rock_1, Grass_01, Plant_2/3 replace the procedural
  box-trees/box-rocks; ~42 trees + 26 rocks scattered on the terrain,
  48 grass tufts/plants lining the trackside band.
- Winding verified: OBJ face winding agrees with outward vertex normals
  on 100% of faces (kart 5834/5836; nature models 100%) — compatible
  with the engine's CCW-from-outside convention.
- Assets tracked in git (nix's flake source copy only sees tracked
  files — untracked assets broke the first build attempt).

**Vertex format:** `Vertex` grew a `mat` float (40 → 44 bytes): a
stylized material coefficient the fragment shader uses to scale a fresnel
rim (0 = matte terrain/road, 0.55 = paint, 1 = polished metal). Pipeline
vertex input extended to 4 attributes.

**Effects (stylized — no shadows, no raytracing):**

- Fresnel rim (Schlick, `pow(1-NdV, 3)`) scaled by `mat`: cool rim light
  on kart paint/chrome at grazing angles.
- Screen-space vignette: gentle corner darkening (`1 - 0.20·(r²/2)^2.5`),
  applied in both scene and sky shaders; needed a new `screen` vec4 in
  the SceneUBO (176 → 192 bytes, static_assert updated).
- Distance fog: unchanged (already in v1).

**Terrain elevation:** the flat ground quad became a tessellated grid
(12 m cells, ~260 m margin): height = three sine waves (wavelengths
~80–300 m, amplitude ≤ ~1.6 m) × smoothstep fade from the track
centerline (flat inside 11 m, full waves past 40 m) − 2 cm under the
road (no z-fighting). Smooth normals via central differences. Scenery
planted at terrain height. Road/curbs/pads stay perfectly flat.

**README:** "Ran on" hardware section (Ryzen 5 7600, 32 GB RAM, RX 7800
XT 16 GB — the 16 GB card the game ran on), model credits, updated
feature list. Screenshot refreshed (sky top / grass corners / vignette
corners verified by pixel stats: top band (111,152,217), grass corner
(51,96,51), sky corner darker than band mean → vignette active).

Evidence: `nix build` green; `--selftest` PASS (world mesh 56,190 verts,
kart meshes 17,514 verts each, 4/4 karts in 99.2 s); `--validate --auto`
clean (~74.6 fps, no layer errors).
## 2026-12-21 — graphics v2: bloom, cel+halftone, terrain, tires, palette

User playtest of the content pass: "feels like v1.1 not v2" — tires the
same colour as the body, no visible vignette/fresnel, flat boring colours,
foliage near nonexistent, no elevation change, trees the size of karts,
no bloom. This pass answers each point.

**Post-process bloom chain** (the big one). New shaders: `post.vert`
(fullscreen triangle, shared), `bright.frag` (soft-knee bright pass,
threshold 0.65 / knee 0.35), `blur.frag` (separable, 2-texel steps at
half res), `composite.frag` (scene + bloom×0.55, saturation 1.12,
vignette `1 − 0.30·(r²/2)²`). Pipeline: scene renders to an offscreen
colour image → bright → blurH → blurV → composite into the swapchain,
with the HUD drawn **inside the composite pass** (pipeline switch after
the fullscreen triangle) so text never blooms. Three half-res bloom
images (A/B/C), one write each, so a single `postRP_`
(initialLayout=UNDEFINED, finalLayout=SHADER_READ) is layout-correct
with no ping-pong juggling. Inter-pass `vkCmdPipelineBarrier`s
(COLOR_ATTACHMENT_WRITE→SHADER_READ): the render-pass-end implicit
dependency has `dstAccessMask = 0` (verified in the local Vulkan spec
copy), so it does not make writes visible to descriptor sampling.
Post samplers at set 0 (LINEAR), screen resolution via push constants.
`resize` + the swapchain out-of-date fallback rebuild the offscreen/bloom
targets and re-bind descriptors.

**Cel shading + halftone** (`scene.frag`): directional light quantized
into three soft-edged bands (~0.34/0.67/1.0); shadowed pixels get a
screen-space 8-px dot grid (comic-book ink). Fresnel boosted
(`vec3(0.50,0.62,0.90)·rim·mat·0.85`) so lit rims cross the bloom
threshold and glow. Vignette moved out of scene/sky into the composite
(it now covers scene + sky together).

**Terrain v2**: amplitudes 0.90/0.50/0.25 → 1.90/1.10/0.55 m, shorter
wavelengths, fade corridor tightened (flat ≤ 9 m from the centerline,
full hills by 32 m, ~3.5 m max); margin 260 → 300 m. Verified safe:
`groundHeight` drives only terrain tessellation + scenery placement —
kart physics runs on the flat plane (respawn sets `pos.y = 0`).

**Scenery v2**: trees 42 → 130 at 2.0–3.4× runtime scale (new `scale`
param on `addModelAt`; all models bake base/root at y=0 so scaling keeps
them planted) — clearly bigger than the karts; rocks 26 → 90 (0.9–1.7×);
trackside grass/plants 48 → 120 (band widened to halfWidth+45); plus 90
extra props scattered over the hills (margin 150 m). Density goes from
~1 prop per 100 m² to a lush world.

**Tire fix** (spatial, not material): the tires share the body-paint
material (Grey_-_40), so the old material-only mapping painted them in
the kart colour. Baked-coord analysis: body paint |z| ≤ 0.37, tires
|z| ≥ 0.47, Grey_-_80 hubs entirely ≥ 0.46 — clean gap, threshold
|z| > 0.42 (rotationY(kPi) preserves |z|, so the test runs pre-flip).
Now: tires dark matte rubber (mat 0.20), hubs bright steel (mat 0.85,
catches the rim), body = kart colour, chassis steel, wing darker shade.
The 180° nose flip is preserved.

**Softer palette**: kart colours desaturated (crimson/blue/green/amber),
grass 0.15/0.40/0.18 → 0.26/0.50/0.27, asphalt + curbs lifted, fog
0.62/0.72/0.86 → 0.68/0.74/0.84, sky zenith 0.24/0.48/0.92 →
0.30/0.52/0.86. The composite's saturation lift keeps them readable.

**Bonus fix**: staging buffers in `uploadImage`/`createVertexBuffer`
were allocated with the raw size instead of `req.size` — RADV rounds
buffer requirements up to 64 B, so the 770,616-byte kart mesh (17,514
verts × 44 B) tripped `VUID-vkBindBufferMemory-None-10741`. Latent
since the content pass introduced the real kart model. Both sites now
allocate `req.size`.

Evidence: `nix build` green; `--selftest` PASS (kart meshes 17,514
verts, 4/4 karts, A1–A4 finish); `--validate --auto --seconds 8` zero
validation errors, ~75 fps with the bloom chain running (bloom is only
exercised here — `--selftest` is headless). Screenshots deferred per
user ("only for repo sake" — take them when asked).

## 2026-12-21 — graphics v2 COMPLETION: elevated road, SSAO, vivid palette, new layout, arcade drift

Playtest critique of the v2 pass: road not elevated (clips through the
hills — "are you this lazy to modify car physics?"), halftone dots
apple-sized, kart hitboxes much bigger than the karts, SSAO missing,
colors still "basics/flat", track layout needs changing (last turn
clips since v1), physics should be proper arcade with drifting.
(Note: an earlier commit in this series says "v3:" in its message —
this is all graphics v2 work; v2 was never finished, not a new version.)

**Road elevation** (the big one). The v2 hills rose right up to a flat
road, which "cut through" them. Now:
- `roadY` profile: periodic sine waves ALONG track progress (3+7+11
  cycles per lap — integer cycles so there is no jump at the start/finish
  seam; amplitudes 2.2/1.2/0.5 m, max slope ~6.5°). `centerline.y =
  roadY`, so road/curbs/pads/checker/banner/item boxes all ride it.
- `groundHeight`: terrain follows the road elevation inside the corridor
  (2 cm below — no trench, no z-fighting) and blends to the rolling
  hills over 18 m past halfWidth+2.
- `Kart::update`: `pos.y = surfaceHeight(progress, lat)` — on the road
  the kart rides roadY, past the curb it blends to terrain over ~3 m.
  Physics stays on the flat XZ plane (laps use progress); reset/respawn
  use road elevation; the chase camera follows p.pos, so it rides the
  hills too.
- Selftest guard: elevation range <= 5 m, seam jump < 0.05 m, terrain
  hugs road at s=0. (Measured: max 3.57 m, seam 0.0006 m.)

**SSAO** (was deferred in v2; user wants it). Half-res screen-space AO:
- `ssao.frag`: world positions reconstructed from depth via the camera
  basis (no inverse matrix), normals from depth gradients, 16-point
  Fibonacci hemisphere kernel rotated per pixel (position hash — stable,
  no flicker), depth-comparison occlusion with bias + range check.
  NaN-safe guards (sky pixels, degenerate reconstruction).
- Depth plumbing: + SAMPLED usage; scene RP depth storeOp DONT_CARE ->
  STORE and finalLayout -> SHADER_READ (DONT_CARE store does not
  guarantee readable contents afterwards). NEAREST depth sampler
  (interpolating depth corrupts reconstruction).
- AO image shares postRP_ (written once per frame — same single-write
  pattern as bloom). Composite: `scene * ao + bloom * strength` (bloom
  glow stays bright; AO darkens crevices/contact shadows). Pool bumped
  to 9 sets / 9 samplers. game.cpp puts near/far in `ubo.screen.zw`.

**Halftone**: 8 px cells -> 3.5 px rotated 45°, dots capped ~2 px, ink
floor softened — micro-dot comic texture, not blobs.

**Hitbox**: baked kart is 2.19 x 1.43 m; the 1.3 m radius (2.6 m
diameter — wider than the kart) fired collisions while karts were
visually far apart. kRad 1.3 -> 0.8.

**Vivid palette** (art direction research: Mario Kart World / Crash /
F1 Race Stars references — kart racers live on saturated, bright,
high-key palettes under sunny daylight, "NOT desaturated"; the v2
softening went the wrong way): vivid crimson/blue/green/amber karts,
meadow-green grass, vivid curbs/pads/item box, sunny haze + sky,
composite saturation 1.12 -> 1.15. Cel/halftone/fresnel/bloom/vignette
untouched (user likes those).

**Track layout**: the old closing turn had a ~0.6 m curvature radius —
tighter than the 14 m road could follow, so the inner edge folded
through itself (the "last turn clipping" since v1; verified by a
2000-sample circumradius scan). New ~1.26 km shape: start/finish
straight, two sweepers, chicane section, gentle wrap. Measured min
radius 21.9 m. Selftest curvature guard: FAIL below 12 m.

**Arcade drift**: old "drift" was brake+steer (drifting while braking,
no slide, binary boost). Now: Shift button; slide outward of the turn
(ramping to ~30% of speed) with 1.45x steering bite; charge to 2.6 s;
release past 0.7 s fires a mini-turbo scaled by charge; spin-down
cancels. Stage-coloured HUD charge meter (grey/blue/orange/purple).
Menu hint + README updated. AI does not drift (lap-time guard held).

Evidence per increment: `nix build` green; `--selftest` PASS (elevation
+ curvature guards); `--validate --auto` zero validation errors at every
step (~74 fps with SSAO running). Commits: 27db034 (road+halftone+
hitbox), 36cc420 (SSAO), 4e27be5 (palette), 15ebdf7 (layout), 7b29388
(drift). Screenshots deferred (user directs when).

## 2026-12-21 — graphics v2 fixes: broken SSAO band, terrain clipping, physics redo

Playtest of the v2 completion pass found three real defects; all fixed
overnight, each with a measurable guard (no screenshots committed).

**SSAO "black line in the middle of the screen"** (fix 21021b3). Added a
`--dump-post` debug readback (one-shot: AO/depth/scene images to raw
files) — the first tool that could see inside the post chain. Pixel
analysis: 838 dark AO pixels in a dense band at rows 176-254/360. Root
cause: ssao.frag's worldFromUV built rays with ndc = uv*2-1, but its
vUV comes from post.vert (y=0 at screen TOP; Vulkan clip -1 = top) while
sky.frag's ray code assumes the opposite convention with an explicit
flip. The rays mirrored vertically: the road half reconstructed as
points above the camera -> garbage normals -> dark speckle band. Fix:
flip the vertical NDC term. After: 221 scattered contact shadows, AO
mean 0.984, 95% of pixels > 0.9.

**Terrain clipping through the track** (fix a64c4af). New selftest guard
measures poke-through directly: rebuild the terrain grid exactly as
Track::build, compare bilinear terrain height (what the GPU interpolates
in a quad) vs the road chord at road+curb latitudes (samples + chord
midpoints, both sides). First run: FAIL 0.071 m — argmax dump showed the
mechanism: terrain vertices used roadY[nearestIndex] (piecewise constant
per 2.455 m sample) while the road ribbon is a continuous chord; at
sample 70 (roadY 1.061 -> 1.339) a straddling cell landed 0.071 m above
the chord. Secondary cause: 12 m grid cells straddling the old
halfWidth+2 blend boundary bled hill heights across the footprint.
Fixes: continuous polyline projection (nearest sample refined onto
adjacent chords) + roadHeightAtS so the plateau IS the road's chord
function 5 cm below it (deeper than the ~3.4 cm max chord sag); plateau
extended to halfWidth+8 (>= cell*sqrt(2) — no footprint cell has an
out-of-plateau vertex); grid 12 -> 6 m; blend 16 m. Measured: 0.0000 m.

**Physics redo** (fix 58b220a). The old model was kinematic: scalar
speed along heading, scripted drift slide offset, positional-teleport
collisions. Rebinding the drift key had not touched the model — the
playtest was right. New own force/impulse core (src/game/physics.hpp;
DECISIONS #26 covers the Jolt/Box2D-vs-own choice): velocity vector
accelerated by engine/brake/grip/drag forces; tire grip spring-damper on
lateral velocity (30 1/s, x0.28 drifting); centrifugal frame term makes
drift slides EMERGENT (velocity lags the rotating nose -> outward slide);
impulse collisions (restitution + tangential friction, momentum
conserved to 1e-4, verified in selftest). Kart inherits
physics::RigidState; `speed` is derived (HUD/AI/selftest unchanged).
Selftest physics scenarios: accel+cap, emergent outward drift slide +
mini-turbo cash, grip bounds, impulse momentum/rebound. AI karts still
finish 3 laps deterministically (111.5 s, twice).

Evidence per fix: nix build green; --selftest PASS with the new guards
(poke 0.0000, physics core OK); --validate --auto zero errors (~74 fps);
20 s soak clean; --dump-post AO/scene healthy. Commits: 21021b3 (SSAO),
a64c4af (terrain), 58b220a (physics). The --dump-post readback stays in
the tree as a debug aid (flag-gated, one-shot, not in the render path).

## 2026-12-21 — v3 playtest-3 fixes (branch `v3`, A-series)

User replayed the v2 completion build and sent a fix list; INSPIRATION.md
(user's NFS/UI research notes) landed as design targets for the AI/UI
passes. Five fixes, each measured:

- **Unbounded memory growth + audio pacing** (`d25edb7`): 300 s soaks via
  `/proc/<pid>/smaps_rollup` showed ~1.5 MB/s RSS growth with fps decay;
  A/B bisect isolated it to per-frame `vkResetCommandPool +
  vkAllocateCommandBuffers` in `beginFrame`. Command buffers now
  pre-allocated per frame-in-flight (reset in place). RSS flat after;
  menu fps 55 -> 74.6. Audio feed re-paced to exactly the sample rate
  (fixed 20 ms sleep was piling surplus into the SDL stream buffer).
- **Playtest-3 gameplay** (`2816411`): tire steer scrub (20 m/s² full at
  top speed) so braking/drift matters ("I never need to brake");
  collision restitution 0.35 -> 0.9 + friction 0.25 -> 0.05 (karts
  rebound keeping ~90% of speed); AI band ±10% -> ±20% + earlier/harder
  braking; base skills 0.90/0.84/0.78 -> 0.96/0.92/0.88 ("AI cars are
  slow").
- **Speed-feel camera** (`8b00cc5`): chase perch 9.5/4.6 -> 7.2/3.3 m;
  dynamic FOV 68° + 16° at top speed, smoothed 3/s; tan(fov/2)
  recomputed per frame so SSAO depth linearisation keeps matching.
- **NFS rubber band + perceptible scrub** (`53b9b81`, INSPIRATION §1):
  band ±30% saturating at 120 m, scaling speed AND accel, both
  directions; scrub ramp full by 16 m/s (was 25 — digital steer at
  15–25 m/s made the old scrub negligible); skills 0.98/0.96/0.94.
  Selftest guard (7) pins both directions. Race 94.1 -> 86.7 s, pack
  finishes within 0.6 s (pressure).
- **Proper spatial AO** (`678be98`): temporal blend reverted (research:
  proper temporal AO needs motion bits — ghosting on moving karts);
  32-sample kernel (speckle 0.069 -> 0.037), smoothstep range-check,
  composite gamma 1.6 (crevice darkening 1.22% -> 8.92%). User:
  "AO looks correct, leave as is."

Evidence per commit: nix build green; --selftest PASS (guard 7 added);
--validate --auto zero errors (~74 fps); 300 s soak RSS flat post-fix;
--dump-post AO stats.

## 2026-12-21 — v3 completion pass (B1–B5)

- **B1 four track layouts + course picker** (`8024b39`): generated as
  Fourier-perturbed ellipses (hand-drafted loops failed the 12 m
  curvature guard at the loop closing — Catmull-Rom overshoot; generated
  loops close smoothly by construction), rounded to 0.1 m. SUNNY
  CIRCUIT 1257 m / SPEEDWAY 1007 m / GRAND PRIX 1420 m / TECH LOOP
  1302 m; min radii 21.9/19.9/44.6/22.8 m. Title-screen picker
  (left/right cycles, track+mesh+bounds rebuild live); `--layout N`.
  Selftest restructured: geometry guards + full race sim on EVERY
  layout — all four build, pass, and race 4/4 (70.0–98.4 s). Validate
  0 errors, 74.3 fps with the bigger meshes (242 k verts max).
- **B4 kart classes + B5 laps + B2 menu picker** (`a13da13`): four
  archetypes (SPRINT/SPEEDSTER/LAUNCHER/HANDLER, ±15% stat tradeoffs,
  class 0 = defaults so headless scenarios unchanged); player picks,
  AI rivals take the other three (field always spans all four,
  distinct paints). Laps 3/5/7 runtime-selectable (`Race::laps`).
  Title screen is a 3-row picker (up/down rows, left/right values)
  with gold highlight + scannable blurb (INSPIRATION §3.3). Menu
  screenshot pixel-verified (1684 gold-highlight pixels in the picker
  band); selftest PASS ×2 byte-identical; validate 0 errors.
- **B3 audio + role-based AI** (`a85a67a`): collision bump event (low
  thud + crack, player-involved significant contacts only); continuous
  drift screech (intensity from drift slip — continuous, not one-shot);
  `setEngine` wired (was never called — hum sat at idle since v1);
  boost whoosh decay fixed (0.965/sample ≈ 3 ms click -> 0.9995/sample
  ≈ 0.2 s); event latch no longer drops tones during a whoosh. AI
  roles: COMET=AGGRESSIVE (late brakes, seeded brake-miss windows),
  BLITZ=STEADY, VOLT=ERRATIC (seeded wobble spikes); ±3 m track-frame
  avoidance of nearby karts. Roles shape the line only — rubber-band
  skill contract untouched (guard 7 green). Selftest sim races the ROLE
  set on all four layouts: PASS ×2 byte-identical, 4/4 finish, validate
  0 errors, 74.3 fps.

(verification gates + merge decision recorded below as they complete)
- Game-UI pass (user-directed): HUD/menu/pause/results rebuilt as
  semi-transparent slanted panels (HUD pipeline alpha blend, RGB-only
  writes after the wallpaper-through-alpha bug); panels sized to
  content; stacks vertically centered; minimap as framed track ribbon.
  Verified: solid-panel pixels 0, 176 distinct colors under a panel
  (scene shows through), ink rows centered ±1 px, gold accent intact.
- v3 close-out: C1 green (selftest x2 byte-identical on b462d45), C2
  green (validate layers, 0 errors). C3 (300 s soak) and C4 (results-
  screen screenshot) closed by OWNER decision: the UI was verified by
  eye (owner) and the soak was deemed unnecessary. v3 FF-merged to main.
