# INSPIRATION — design references for the finishing pass

Captured from the user (playtest + research notes, 2026-12-21). These are the
design targets for the v3 finishing pass: AI behavior (A3/B3) and UI/menus
(B2). Treat each section as a checklist while implementing.

## 1. Rubber-banding (catch-up logic) — NFS Black Box era (Underground 2,
##    Most Wanted 2005, Carbon)

The biggest signature of classic NFS AI was rubber-banding:

- Instead of simulating truly independent lap-by-lap pace, the game
  **dynamically tuned rival speed/acceleration relative to the player's
  position**.
- Fall behind and rivals often **eased up**; build a huge lead and they'd
  **suddenly claw back**.
- It kept finishes close, though players frequently noticed it most after a
  single late crash or when opponents ignored normal car limits.

Implementation notes for NITRO KART:

- Band must be **perceptible in a single lap**: react within ~100-150 m of
  gap (not 220+ m), amplitude ~±25-30% on BOTH top speed and acceleration.
- Both directions matter: trailing karts catch up when the player leads;
  leading karts ease off when the player is behind (keeps the pack close).
- Guard against the "ignored car limits" feel: the band scales the AI's
  *own* physics inputs (skill), it does not teleport or bypass collision/
  grip — karts still race like cars.

## 2. Track lines & role-based behavior

Classic racer AI mostly followed **predefined routes/lanes with simple
avoidance and aggression rules** rather than reading physics the way a human
does. That's why AI drivers could look robotic on straightaways yet
occasionally make **very un-human mistakes** (clipping traffic, over-committing
to a line, or getting stuck after a pileup).

Implementation notes for NITRO KART:

- Keep the centerline-following line (it reads well), but give each rival a
  **role/aggression trait** (e.g. one aggressive blocker, one steady
  pacing kart, one loose/erratic) instead of four identical brains.
- Occasional **human-like mistakes**: brief line over-commitment (wobble
  spike) or a late braking miss into a corner — bounded, deterministic
  (seeded), and never enough to break the selftest invariants.
- Simple avoidance: bias the lookahead target away from a nearby kart rather
  than trying to "read physics".

## 3. Great racing-game UI — "gets out of the way at 200 mph"

Players read HUD elements in split-second glances, often from couch distance
or under heavy motion: **readability and eye travel matter more than
decorative flourishes**.

### 3.1 HUD hierarchy & eye travel

- **Protect the apex**: keep the center of the screen clear so braking zones,
  curbs, and rival bumpers stay unobstructed.
- **Show only what matters right now**: group essentials — speed/gear,
  position, lap/delta, minimap — into tight corners; hide secondary telemetry
  (tire temps, damage, boost meters) until relevant or toggled.
- **Anchor to the fantasy**: mix non-diegetic overlays with diegetic/spatial
  cues (shift lights, brake-zone markers, tail-light warnings) so players
  don't bounce their eyes off-screen.

### 3.2 Split-second legibility

- **Tabular, high-contrast typography**: monospace/tabular numerals so lap
  timers and speedometers don't jitter horizontally as digits change; strong
  contrast against bright skyboxes and asphalt.
- **Multi-channel feedback**: pair UI changes with SFX/VFX/lighting so a
  penalty or milestone registers even if the player isn't staring at the
  gauge.
- **Guard worst-case states**: wrong-way alerts, HUD text expansion, glare.

### 3.3 Fast, frictionless menus & garages

- **Lead with the primary loop**: "Race"/"Continue" front and center; credits
  and deep settings out of the way.
- **Scannable mode cards**: short, punchy descriptions instead of walls of
  text.
- **Input-first navigation**: instant back/confirm muscle memory, snappy
  transitions — nothing kills momentum like sluggish submenus.

### 3.4 Prototype in motion, not static mockups

- Test HUD legibility **over live gameplay footage** (we verify via
  `grim` screenshots + pixel stats during races, not just menus).
- Componentize: one HUD kit (gauges, badges, lap board, minimap) reused
  across all states (countdown, race, photo finish, results).

## Application map (v3 finishing pass)

- §1 -> `ai.cpp` rubber band (A3b): faster react, ±~30%, speed+accel.
- §2 -> `ai.cpp` roles/mistakes (B3): per-kart aggression + bounded wobble.
- §3 -> B2 UI pass: HUD corners (speed/pos/lap/minimap), tabular-ish digits
  (fixed-width spacing in the font atlas HUD), high contrast, results screen
  polish, title-screen course picker as a scannable card row.