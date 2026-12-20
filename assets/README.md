# External assets (all CC0)

NITRO KART v1 was 100% procedural. The `content-pass` branch adds real
3D models for the karts and scenery. Every file here is **CC0-1.0
(public domain)** — free for any use, commercial included, no attribution
required (credited here anyway, per good practice).

Models are **not** loaded at runtime: `tools/obj2h.cjs` converts them to
embedded C headers at build time (same pattern as the shader pipeline),
keeping the build self-contained and headless-testable.

## Kart — "Racing Kart"

- Source: https://opengameart.org/content/racing-kart
- Author: Keith (Fertile Soil Productions), 2018-07-25
- License: CC0 (as listed on the asset page)
- Files: `kart/kart.obj`, `kart/kart.mtl` (unmodified download)
- Used as: the four racing karts. 5,836 triangles, materials Grey_20/40/60/80
  + Blue; embedded at 0.55 scale with wheels anchored at y=0 (see
  `CMakeLists.txt` / `Track::buildKartMesh`). The model ships nose-toward
  -X; `Track::buildKartMesh` bakes a 180° yaw flip so the nose leads the
  kart's heading (playtest caught the backwards driving).

## Nature pack — Kenney "3D Nature Pack"

- Source: https://opengameart.org/content/3d-nature-pack
- Author: Kenney Vleugels (www.kenney.nl), 2015-04-28
- License: CC0 — full license text included as `nature/LICENSE.txt`
  ("Credit Kenney or www.kenney.nl would be nice but is not mandatory")
- Files used (unmodified downloads): `Tree_01`, `Tree_02`, `Grass_01`,
  `Rock_1_01`, `Rock_3_01`, `Tall_Rock_1_01`, `Plant_2_01`, `Plant_3_01`
  (OBJ + MTL pairs; SketchUp exports, units = meters).
- Used as: trees, rocks and grass tufts scattered on the terrain
  (`Track::build` scenery pass). The rest of the pack (cliffs, campfires,
  waterfalls...) was deliberately not included — only what the game uses.

## Verification notes

- Kart OBJ: face winding agrees with outward vertex normals on
  5,834/5,836 faces (100%) — compatible with the engine's
  CCW-from-outside convention (`VK_FRONT_FACE_COUNTER_CLOCKWISE`).
- All licenses were verified on the source pages (OpenGameArt asset
  listings) before downloading; both pages state CC0 explicitly.