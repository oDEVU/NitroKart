// main.cpp — NITRO KART entry point.
//
// Modes:
//   (default)      full game: menu -> race -> results
//   --selftest     headless race simulation with assertions (CI/test mode)
//   --auto         AI drives the player kart (smoke runs, screenshots)
//   --seconds N    exit after N seconds of game time
//   --validate     enable Vulkan validation layers
//   --layout N     B1: start on circuit N (title-screen picker; 0..3)
//   --dump-post    DEBUG: one-shot readback of the post-chain images (AO/
//                  depth/scene) to raw files ~2.5 s into the race, for
//                  offline pixel analysis (--dump-dir DIR, default
//                  /tmp/opencode/dump). Not part of the render path.
//   --width/--height/--seed
#include <SDL3/SDL.h>
#include "game/game.hpp"
#include "game/race.hpp"
#include "game/track.hpp"
#include "game/kart.hpp"
#include "game/ai.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <string>

namespace {

// Mesh sanity: every vertex finite and inside sane world bounds. (Catches
// the "runaway vertex" class of render glitches headlessly.)
static bool scanMesh(const char* tag, const std::vector<nk::Vertex>& v) {
  for (const auto& vt : v) {
    const float* f = &vt.pos[0];
    bool bad = false;
    for (int i = 0; i < 3; i++) {
      if (!std::isfinite(f[i]) || std::fabs(f[i]) > 5000.f) bad = true;
    }
    for (int i = 0; i < 4; i++) {
      if (!std::isfinite(vt.color[i]) || vt.color[i] < -1.f || vt.color[i] > 2.f) bad = true;
    }
    for (int i = 0; i < 3; i++) {
      if (!std::isfinite(vt.normal[i])) bad = true;
    }
    if (bad) {
      std::printf("[selftest] FAIL: bad vertex in %s (pos %.2f %.2f %.2f)\n", tag,
                  vt.pos[0], vt.pos[1], vt.pos[2]);
      return false;
    }
  }
  std::printf("[selftest] mesh %s: %zu verts OK\n", tag, v.size());
  return true;
}

// Validate one circuit's geometry (B1: every layout must pass): length,
// road-elevation profile, curvature, terrain poke-through, world mesh and
// centerline bounds. Prints the measured values; false = first guard failed.
static bool validateTrackGeometry(const nk::Track& tr, const char* name) {
  using namespace nk;
  std::printf("[selftest] === layout '%s' ===\n", name);
  std::printf("[selftest] track: %d samples, %.1f m, halfWidth %.1f\n",
              (int)tr.sampleCount, tr.totalLen, tr.halfWidth);
  if (tr.totalLen < 200.f || tr.totalLen > 5000.f) {
    std::printf("[selftest] FAIL: track length out of range\n");
    return false;
  }

  // --- road elevation profile (graphics v2): periodic (no jump at the
  // start/finish seam), in range, and terrain hugs the road on the plateau
  // (kCorridorDepth below — no trench where hills meet the road, no
  // z-fighting, deeper than the road's chord sag).
  {
    float maxAbs = 0.f;
    for (float y : tr.roadY) maxAbs = std::max(maxAbs, std::fabs(y));
    if (maxAbs > 5.0f) {
      std::printf("[selftest] FAIL: road elevation out of range (%.2f m)\n", maxAbs);
      return false;
    }
    float seam = std::fabs(tr.roadHeightAtS(tr.totalLen - 0.01f) -
                           tr.roadHeightAtS(0.f));
    if (seam > 0.05f) {
      std::printf("[selftest] FAIL: elevation seam jump (%.4f m)\n", seam);
      return false;
    }
    Vec3 c0 = tr.pointAtS(0.f);
    float gh0 = tr.groundHeight(c0.x, c0.z);
    float want = tr.roadHeightAtS(0.f) - Track::kCorridorDepth;
    if (std::fabs(gh0 - want) > 0.01f) {
      std::printf("[selftest] FAIL: terrain does not follow road at s=0 (%.3f vs %.3f)\n",
                  gh0, want);
      return false;
    }
    std::printf("[selftest] road elevation: max %.2f m, seam %.4f m, terrain@road %.3f m\n",
                maxAbs, seam, gh0);
  }

  // --- curvature guard: no corner may be tighter than the road can
  // physically follow. 3-point circumradius on every other centerline
  // sample; require >= 12 m (halfWidth 7 + curbs 0.7 + margin).
  {
    float minR = 1e30f;
    int n = (int)tr.centerline.size();
    for (int i = 0; i < n; i += 2) {
      const Vec3& a = tr.centerline[(i + n - 2) % n];
      const Vec3& b = tr.centerline[i];
      const Vec3& c = tr.centerline[(i + 2) % n];
      float ab = std::hypot(b.x - a.x, b.z - a.z);
      float bc = std::hypot(c.x - b.x, c.z - b.z);
      float ca = std::hypot(a.x - c.x, a.z - c.z);
      float area = std::fabs((b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x)) / 2.f;
      if (area < 1e-6f) continue; // straight: no curvature
      float R = ab * bc * ca / (4.f * area);
      minR = std::min(minR, R);
    }
    if (minR < 12.0f) {
      std::printf("[selftest] FAIL: corner too tight (min radius %.2f m)\n", minR);
      return false;
    }
    std::printf("[selftest] track curvature: min radius %.1f m OK\n", minR);
  }

  // --- terrain poke-through guard: the terrain mesh must never rise above
  // the road surface inside the road+curb footprint. Rebuild the terrain grid
  // exactly as Track::build does and compare the bilinear terrain height with
  // the road surface height at road-sample latitudes.
  {
    const float CELL = Track::kTerrainCell, MARGIN = Track::kTerrainMargin;
    float minX = 1e30f, maxX = -1e30f, minZ = 1e30f, maxZ = -1e30f;
    for (const auto& p : tr.centerline) {
      minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
      minZ = std::min(minZ, p.z); maxZ = std::max(maxZ, p.z);
    }
    float x0 = minX - MARGIN, z0 = minZ - MARGIN;
    int nx = (int)std::ceil((maxX + MARGIN - x0) / CELL);
    int nz = (int)std::ceil((maxZ + MARGIN - z0) / CELL);
    std::vector<float> h((size_t)(nx + 1) * (nz + 1));
    for (int iz = 0; iz <= nz; iz++)
      for (int ix = 0; ix <= nx; ix++)
        h[(size_t)iz * (nx + 1) + ix] = tr.groundHeight(x0 + ix * CELL, z0 + iz * CELL);
    auto terrainAt = [&](float x, float z) -> float {
      float fx = std::clamp((x - x0) / CELL, 0.f, (float)nx - 1e-3f);
      float fz = std::clamp((z - z0) / CELL, 0.f, (float)nz - 1e-3f);
      int ix = (int)fx, iz = (int)fz;
      float tx = fx - ix, tz = fz - iz;
      size_t i00 = (size_t)iz * (nx + 1) + ix;
      return h[i00] * (1 - tx) * (1 - tz) + h[i00 + 1] * tx * (1 - tz) +
             h[i00 + nx + 1] * (1 - tx) * tz + h[i00 + nx + 2] * tx * tz;
    };
    const float lats[] = {0.f, 3.5f, 7.0f, 7.7f};
    float maxPoke = 0.f;
    int worstI = -1, worstPass = -1;
    float worstLat = 0, worstSgn = 0, worstTh = 0, worstRoadH = 0, worstX = 0, worstZ = 0;
    int n = (int)tr.centerline.size();
    for (int i = 0; i < n; i++) {
      for (int pass = 0; pass < 2; pass++) {
        float s = pass == 0 ? tr.cumLen[i]
                            : (tr.cumLen[i] + tr.cumLen[i + 1]) * 0.5f;
        Vec3 pt = tr.pointAtS(s);
        Vec3 t = tr.tangentAtS(s);
        Vec3 nrm{-t.z, 0.f, t.x};
        float roadH = pass == 0 ? tr.roadY[i] : tr.roadHeightAtS(s);
        for (float lat : lats)
          for (float sgn : {1.f, -1.f}) {
            float wx = pt.x + nrm.x * lat * sgn, wz = pt.z + nrm.z * lat * sgn;
            float th = terrainAt(wx, wz);
            if (th - roadH > maxPoke) {
              maxPoke = th - roadH;
              worstI = i; worstPass = pass; worstLat = lat; worstSgn = sgn;
              worstTh = th; worstRoadH = roadH; worstX = wx; worstZ = wz;
            }
          }
      }
    }
    if (worstI >= 0) {
      int ni = tr.nearestIndex(Vec3{worstX, 0, worstZ});
      std::printf("[selftest] poke argmax: sample %d pass %d lat %.1f sgn %+.0f "
                  "terrain %.3f road %.3f | groundHeight %.3f roadY[ni=%d]=%.3f "
                  "roadY[i]=%.3f roadY[i+1]=%.3f\n",
                  worstI, worstPass, worstLat, worstSgn, worstTh, worstRoadH,
                  tr.groundHeight(worstX, worstZ), ni, tr.roadY[ni],
                  tr.roadY[worstI], tr.roadY[(worstI + 1) % n]);
    }
    if (maxPoke > 0.01f) {
      std::printf("[selftest] FAIL: terrain pokes through road (%.3f m above)\n", maxPoke);
      return false;
    }
    std::printf("[selftest] terrain poke-through: max %.4f m (guard <= 0.01)\n", maxPoke);
  }

  // --- world mesh sanity + centerline bounds.
  if (!scanMesh("world", tr.worldVerts)) return false;
  for (const auto& p : tr.centerline) {
    if (!std::isfinite(p.x) || !std::isfinite(p.z) ||
        std::fabs(p.x) > 5000.f || std::fabs(p.z) > 5000.f) {
      std::printf("[selftest] FAIL: runaway centerline point (%.2f, %.2f)\n", p.x, p.z);
      return false;
    }
  }
  return true;
}

// Headless race sim on one track: 4 AI karts, 3 laps, 1/60 s ticks. Asserts
// physics invariants every tick; true if all 4 finish within the 400 s budget.
static bool runRaceSim(const nk::Track& tr, const char* name) {
  using namespace nk;
  const char* names[4] = {"A1", "A2", "A3", "A4"};
  const float skills[4] = {0.98f, 0.96f, 0.94f, 0.92f};
  const float lats[4] = {-4.5f, -1.5f, 1.5f, 4.5f};

  Kart karts[4];
  AIController ais[4];
  // B3: the sim races the ROLE set too (aggressive/steady/erratic/steady)
  // so bounded-mistake behavior is covered by the finishability +
  // per-tick invariants on every layout.
  const int roles[4] = {AGGRESSIVE, STEADY, ERRATIC, STEADY};
  for (int i = 0; i < 4; i++) {
    karts[i].id = i;
    karts[i].name = names[i];
    karts[i].reset(tr, 0.f, lats[i]);
    ais[i].reset(skills[i], 0xA111CEu + uint64_t(i) * 7919u, roles[i]);
  }

  constexpr float dt = 1.f / 60.f;
  constexpr int kMaxTicks = int(400.f / dt); // 400 s budget
  int tick = 0;
  int finished = 0;
  for (; tick < kMaxTicks; tick++) {
    float t = float(tick) * dt;
    for (int i = 0; i < 4; i++) {
      // Full field passed (B3 avoidance is exercised in the sim too).
      ais[i].update(karts[i], tr, t, karts[0].progress, 3, karts, 4);
      karts[i].update(dt, tr, t, 3);

      // Invariants.
      if (!std::isfinite(karts[i].pos.x) || !std::isfinite(karts[i].pos.z) ||
          !std::isfinite(karts[i].yaw) || !std::isfinite(karts[i].speed) ||
          !std::isfinite(karts[i].progress)) {
        std::printf("[selftest] FAIL: non-finite state, kart %d tick %d\n", i, tick);
        return false;
      }
      if (std::fabs(karts[i].speed) > 65.f) {
        // boost top speed = maxSpeed * 1.38; headroom above it
        std::printf("[selftest] FAIL: speed %.2f > 65, kart %d tick %d\n",
                    karts[i].speed, i, tick);
        return false;
      }
      if (karts[i].progress < -1e-3f ||
          karts[i].progress >= 3.f * tr.totalLen + 100.f) {
        std::printf("[selftest] FAIL: progress %.2f out of [0, %.1f), kart %d tick %d\n",
                    karts[i].progress, 3.f * tr.totalLen + 100.f, i, tick);
        return false;
      }
      if (karts[i].lapsDone < 0 || karts[i].lapsDone > 3) {
        std::printf("[selftest] FAIL: lapsDone %d, kart %d\n", karts[i].lapsDone, i);
        return false;
      }
      if (karts[i].lat > tr.halfWidth + 12.f) {
        std::printf("[selftest] FAIL: lateral %.2f > %.2f, kart %d tick %d\n",
                    karts[i].lat, tr.halfWidth + 12.f, i, tick);
        return false;
      }
    }
    finished = 0;
    for (int i = 0; i < 4; i++) finished += karts[i].finished ? 1 : 0;
    if (finished == 4) break;
  }

  bool allFinished = finished == 4;
  std::printf("[selftest] race '%s': %d/4 karts in %.1f s\n", name, finished,
              float(tick) * dt);
  for (int i = 0; i < 4; i++) {
    std::printf("[selftest]   %s: laps=%d best=%.2fs finish=%s\n", karts[i].name,
                karts[i].lapsDone,
                karts[i].bestLap < 1e8f ? karts[i].bestLap : -1.f,
                karts[i].finished ? "yes" : "no");
  }
  return allFinished;
}

int runSelftest(uint64_t seed) {
  using namespace nk;

  // --- B1: every circuit layout must build and pass the geometry guards.
  for (int L = 0; L < Track::layoutCount(); L++) {
    const TrackLayout& lay = Track::layouts()[L];
    Track geo = Track::build(lay.controlPoints, seed);
    if (!validateTrackGeometry(geo, lay.name)) return 1;
  }

  // --- track-independent meshes.
  if (!scanMesh("itembox", Track::buildItemBoxMesh())) return 1;
  for (int i = 0; i < 4; i++) {
    if (!scanMesh("kart", Track::buildKartMesh(Vec4{0.5f, 0.5f, 0.5f, 1}))) return 1;
  }

  // --- physics core checks (v2 physics redo): karts are now real rigid
  // bodies — velocity vector accelerated by forces, tire grip spring,
  // centrifugal drift slide (emergent, not scripted), impulse collisions.
  // These mini scenarios pin the new model down. (Default track for reset.)
  Track tr = Track::build(Track::defaultControlPoints(), seed);
  {
    using namespace nk::physics;
    const float dt = 1.f / 60.f;

    // (1) Acceleration is force-driven and capped at top speed.
    {
      RigidState s;
      Tuning t;
      Forces f;
      f.throttle = 1.f;
      f.maxSpeed = 40.f;
      float prev = 0.f, maxSeen = 0.f;
      for (int i = 0; i < 600; i++) { // 10 s
        stepVehicle(s, f, t, dt);
        if (s.longSpeed() < prev - 1e-4f) {
          std::printf("[selftest] FAIL: speed dropped under throttle (%.2f -> %.2f)\n",
                      prev, s.longSpeed());
          return 1;
        }
        prev = s.longSpeed();
        maxSeen = std::max(maxSeen, s.longSpeed());
      }
      if (std::fabs(maxSeen - 40.f) > 0.5f) {
        std::printf("[selftest] FAIL: top speed not reached/capped (%.2f)\n", maxSeen);
        return 1;
      }
    }

    // (2) Drift slide is EMERGENT: at speed, drift+steer makes the kart
    // slide outward of the turn (velocity vector lags the rotating heading
    // via the centrifugal frame term + reduced grip). Releasing past 0.7 s
    // must cash a mini-turbo.
    {
      Kart k;
      k.reset(tr, 0.f, 0.f);
      for (int i = 0; i < 180; i++) { // 3 s on the start straight -> ~40 m/s
        k.throttle = 1.f;
        k.update(dt, tr, float(i) * dt, 3);
      }
      if (k.speed < 30.f) {
        std::printf("[selftest] FAIL: kart did not reach speed (%.2f)\n", k.speed);
        return 1;
      }
      for (int i = 0; i < 43; i++) { // 0.72 s of drift + steer 0.5
        k.throttle = 1.f; k.steer = 0.5f; k.drift = 1.f;
        k.update(dt, tr, 3.f + float(i) * dt, 3);
      }
      if (!k.drifting) {
        std::printf("[selftest] FAIL: drift not active\n");
        return 1;
      }
      // steer=+1 turns toward +lateral; centrifugal slide is outward
      // (velocity lags) => latSpeed must be clearly negative.
      if (k.latSpeed() > -2.5f) {
        std::printf("[selftest] FAIL: no drift slide (latSpeed %.2f)\n", k.latSpeed());
        return 1;
      }
      for (int i = 0; i < 5; i++) { // release
        k.throttle = 1.f; k.steer = 0.f; k.drift = 0.f;
        k.update(dt, tr, 3.72f + float(i) * dt, 3);
      }
      if (k.boostTimer <= 0.f) {
        std::printf("[selftest] FAIL: mini-turbo not cashed on drift release\n");
        return 1;
      }
    }

    // (3) Tire grip: normal cornering keeps slip modest (the grip spring
    // tracks heading within ~1/gripStiff s); drift grip is what permits
    // the slide.
    {
      RigidState s;
      s.vel = Vec3{40.f, 0.f, 0.f};
      Tuning t;
      Forces f;
      f.steer = 1.f;
      f.maxSpeed = 40.f;
      for (int i = 0; i < 60; i++) stepVehicle(s, f, t, dt); // 1 s of steering
      if (std::fabs(s.latSpeed()) > 6.f) {
        std::printf("[selftest] FAIL: normal grip too loose (latSpeed %.2f)\n",
                    s.latSpeed());
        return 1;
      }
    }

    // (4) Impulse collisions conserve momentum exactly (equal and opposite
    // impulses) and karts rebound instead of teleporting apart.
    {
      RigidState a, b;
      a.pos = Vec3{0, 0, 0}; a.vel = Vec3{30.f, 0, 0}; a.yaw = 0.f;
      b.pos = Vec3{1.f, 0, 0}; b.vel = Vec3{-10.f, 0, 0}; b.yaw = kPi;
      // Overlap (dist 1.0 < 2r = 1.6), head-on approach.
      Vec3 pBefore = a.vel + b.vel;
      collideKarts(a, b, 0.8f, Tuning{});
      Vec3 pAfter = a.vel + b.vel;
      if ((pAfter - pBefore).length() > 1e-4f) {
        std::printf("[selftest] FAIL: collision momentum not conserved\n");
        return 1;
      }
      Vec3 n = (b.pos - a.pos).normalized();
      float vRelN = (b.vel - a.vel).dot(n);
      if (vRelN < -1e-3f) {
        std::printf("[selftest] FAIL: karts still approaching after collision (%.2f)\n",
                    vRelN);
        return 1;
      }
    }

    // (5) Tire scrub makes braking matter (playtest-3: "I never need to
    // brake"): at top speed, throttle + full steer must LOSE speed — the
    // scrub (22 m/s^2, full by 16 m/s) outweighs engine accel (16) — so
    // flat-out cornering is not free; brake or drift into turns.
    {
      RigidState s;
      s.vel = Vec3{40.f, 0.f, 0.f};
      Tuning t;
      Forces f;
      f.throttle = 1.f;
      f.steer = 1.f;
      f.maxSpeed = 40.f;
      float v0 = s.longSpeed();
      for (int i = 0; i < 60; i++) stepVehicle(s, f, t, dt); // 1 s
      if (s.longSpeed() >= v0) {
        std::printf("[selftest] FAIL: steer scrub missing (%.2f -> %.2f), "
                    "braking would never matter\n", v0, s.longSpeed());
        return 1;
      }
    }

    // (6) Collision bounce quality (playtest-3: "karts just slow down very
    // much... better to bounce off each other"): head-on equal-speed
    // contact must rebound with ~most of the speed kept (restitution 0.9),
    // not collapse it (the old 0.35 left ~35%).
    {
      RigidState a, b;
      a.pos = Vec3{0, 0, 0}; a.vel = Vec3{30.f, 0, 0}; a.yaw = 0.f;
      b.pos = Vec3{1.f, 0, 0}; b.vel = Vec3{-30.f, 0, 0}; b.yaw = kPi;
      collideKarts(a, b, 0.8f, Tuning{});
      if (std::fabs(a.longSpeed()) < 0.75f * 30.f ||
          std::fabs(b.longSpeed()) < 0.75f * 30.f) {
        std::printf("[selftest] FAIL: collision ate speed (%.2f / %.2f), "
                    "bounce too weak\n", a.longSpeed(), b.longSpeed());
        return 1;
      }
    }

    // (7) Rubber band is real (playtest: "AI too slow, I win almost no
    // pressure" — docs/INSPIRATION.md §1): a kart far behind the player
    // must have its skill pulled UP toward the player's pace (NFS-style
    // catch-up, ±30% saturating at 120 m of gap), and a kart ahead must be
    // eased OFF. Both directions, bounded.
    {
      Kart g;
      g.reset(tr, 0.f, 0.f);
      AIController rb;
      rb.reset(1.f, 12345u);
      g.progress = 0.f;
      rb.update(g, tr, 0.f, 200.f, 3); // player 200 m ahead -> claw back
      if (!(g.skill > 1.25f)) {
        std::printf("[selftest] FAIL: rubber band inactive (skill %.2f)\n",
                    g.skill);
        return 1;
      }
      g.progress = 200.f;
      rb.update(g, tr, 0.f, 0.f, 3); // player 200 m behind -> ease off
      if (!(g.skill < 0.75f)) {
        std::printf("[selftest] FAIL: rubber band one-way (skill %.2f)\n",
                    g.skill);
        return 1;
      }
    }

    std::printf("[selftest] physics core: accel+cap, emergent drift slide, "
                "grip, impulse momentum, steer scrub, bounce quality, "
                "rubber band OK\n");
  }

  // --- full race sim on EVERY layout (finishability + per-tick invariants).
  for (int L = 0; L < Track::layoutCount(); L++) {
    Track raceTr = Track::build(Track::layouts()[L].controlPoints, seed);
    if (!runRaceSim(raceTr, Track::layouts()[L].name)) {
      std::printf("[selftest] FAIL: race on '%s' did not finish all karts\n",
                  Track::layouts()[L].name);
      return 1;
    }
  }

  std::printf("[selftest] PASS\n");
  return 0;
}

} // namespace

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IONBF, 0); // unbuffered: see progress before a hang
  uint32_t width = 1280, height = 720;
  bool validation = false;
  bool selftest = false;
  bool autoDrive = false;
  bool dumpPost = false;
  const char* dumpDir = "/tmp/opencode/dump";
  float maxSeconds = 0.f;
  uint64_t seed = 0x1234;
  int layout = 0;

  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--selftest") selftest = true;
    else if (a == "--auto") autoDrive = true;
    else if (a == "--validate") validation = true;
    else if (a == "--seconds" && i + 1 < argc) maxSeconds = std::atof(argv[++i]);
    else if (a == "--width" && i + 1 < argc) width = uint32_t(std::atoi(argv[++i]));
    else if (a == "--height" && i + 1 < argc) height = uint32_t(std::atoi(argv[++i]));
    else if (a == "--seed" && i + 1 < argc) seed = std::strtoull(argv[++i], nullptr, 10);
    else if (a == "--layout" && i + 1 < argc) layout = std::atoi(argv[++i]);
    else if (a == "--dump-post") dumpPost = true; // DEBUG: raw AO/depth/scene readback
    else if (a == "--dump-dir" && i + 1 < argc) dumpDir = argv[++i];
    else {
      std::fprintf(stderr, "unknown flag: %s\n", argv[i]);
      return 2;
    }
  }

  if (selftest) return runSelftest(seed);

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }

  SDL_Window* window = SDL_CreateWindow("NITRO KART", int(width), int(height), 0);
  if (!window) {
    std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }

  nk::Game game;
  nk::GameOptions opts;
  opts.autoDrive = autoDrive;
  opts.validate = validation;
  opts.seed = seed;
  opts.layout = layout;
  std::string err;
  if (!game.init(window, width, height, opts, &err)) {
    std::fprintf(stderr, "Game init failed: %s\n", err.c_str());
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  std::printf("[nitro-kart] initialized (%ux%u, %s drive, layout %d)\n", width, height,
              autoDrive ? "auto" : "manual", layout);
  if (dumpPost) game.setDumpPost(dumpDir);

  game.run(maxSeconds);
  game.shutdown();
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}