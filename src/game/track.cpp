// track.cpp — circuit construction: spline, road, curbs, pads, scenery.
#include "track.hpp"
#include <cmath>
#include <algorithm>
#include <cstring>
// Embedded CC0 models (generated at build time by tools/obj2h.cjs;
// sources + licenses in assets/README.md).
#include "kart_model.h"
#include "tree_model_1.h"
#include "tree_model_2.h"
#include "rock_model_1.h"
#include "rock_model_3.h"
#include "tallrock_model.h"
#include "grass_model.h"
#include "plant_model_2.h"
#include "plant_model_3.h"

namespace nk {

std::vector<Vec3> Track::defaultControlPoints() {
  // v2 layout redesign: the old circuit's closing turn (the segment back to
  // the start line) had a ~0.6 m curvature radius — far tighter than the
  // 14 m road width — so the inner road edge folded through itself and
  // "clipped" (visible since v1, unignorable once the game looked good).
  //
  // New shape (~1.26 km lap): long start/finish straight, two fast sweepers
  // up the right side, a chicane section across the top for character, and
  // a gentle wrap approach into the start line. Verified min curvature
  // radius ~21 m (>> road half-width 7 m + curbs); the selftest asserts it.
  // Elevation rides on top via the roadY profile (waves along s).
  return {
      {0, 0, 0},     {280, 0, 0},   {390, 0, 85},  {375, 0, 215},
      {265, 0, 285}, {170, 0, 250}, {90, 0, 285},  {20, 0, 210},
      {-30, 0, 120}, {-60, 0, 55},
  };
}

// --- B1: additional circuit layouts (course picker) -----------------------
// Each is a gentle closed loop; every one is validated by --selftest (length
// 200..5000 m, min curvature radius >= 12 m, elevation seam, poke-through).
// The oval + GP/tech control points were generated as Fourier-perturbed
// ellipses (smooth, evenly spaced -> no Catmull-Rom overshoot) and rounded to
// 0.1 m; min radii 19.9 / 44.6 / 22.8 m respectively (guard floor 12 m).

static std::vector<Vec3> sunnySpeedwayPoints() {
  // Fast oval sprint (~1.0 km): long start straight, two big sweepers.
  return {
      {0, 0, 0},     {200, 0, 0},   {280, 0, 40},  {310, 0, 110},
      {280, 0, 180}, {200, 0, 220}, {40, 0, 220},  {-40, 0, 180},
      {-70, 0, 110}, {-40, 0, 40},
  };
}

static std::vector<Vec3> grandPrixPoints() {
  // Long flowing circuit (~1.4 km): wide sweepers, gentle elevation crests.
  return {
      {274.7f, 0, 71.5f},  {140.5f, 0, 114.4f}, {25.3f, 0, 125.1f},
      {-101.8f, 0, 148.2f}, {-244.4f, 0, 113.7f}, {-273.4f, 0, 20.9f},
      {-220.3f, 0, -57.3f}, {-152.7f, 0, -124.3f}, {-32.5f, 0, -161.2f},
      {93.9f, 0, -136.7f},  {197.3f, 0, -91.8f},  {293.4f, 0, -22.4f},
  };
}

static std::vector<Vec3> techLoopPoints() {
  // Technical loop (~1.3 km): alternating gentle bends, more corner variety.
  return {
      {248.6f, 0, 42.8f},   {166.1f, 0, 107.0f},  {70.2f, 0, 116.6f},
      {4.7f, 0, 165.1f},    {-88.5f, 0, 166.5f},  {-134.1f, 0, 95.6f},
      {-193.6f, 0, 41.8f},  {-248.6f, 0, -42.8f}, {-166.1f, 0, -107.0f},
      {-70.2f, 0, -116.6f}, {-4.7f, 0, -165.1f},  {88.5f, 0, -166.5f},
      {134.1f, 0, -95.6f},  {193.6f, 0, -41.8f},
  };
}

const std::vector<TrackLayout>& Track::layouts() {
  static const std::vector<TrackLayout> L = {
      {"SUNNY CIRCUIT", defaultControlPoints()},
      {"SUNNY SPEEDWAY", sunnySpeedwayPoints()},
      {"GRAND PRIX", grandPrixPoints()},
      {"TECH LOOP", techLoopPoints()},
  };
  return L;
}

// Closed Catmull-Rom point at global parameter u in [0, N).
static Vec3 catmullClosed(const std::vector<Vec3>& pts, float u) {
  int N = (int)pts.size();
  int i = (int)std::floor(u);
  float t = u - i;
  auto P = [&](int k) { return pts[((k % N) + N) % N]; };
  Vec3 p0 = P(i - 1), p1 = P(i), p2 = P(i + 1), p3 = P(i + 2);
  float t2 = t * t, t3 = t2 * t;
  Vec3 r;
  r.x = 0.5f * ((2 * p1.x) + (-p0.x + p2.x) * t +
                (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 +
                (-p0.x + 3 * p1.x - 3 * p2.x + p3.x) * t3);
  r.y = 0.5f * ((2 * p1.y) + (-p0.y + p2.y) * t +
                (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 +
                (-p0.y + 3 * p1.y - 3 * p2.y + p3.y) * t3);
  r.z = 0.5f * ((2 * p1.z) + (-p0.z + p2.z) * t +
                (2 * p0.z - 5 * p1.z + 4 * p2.z - p3.z) * t2 +
                (-p0.z + 3 * p1.z - 3 * p2.z + p3.z) * t3);
  return r;
}

// Append an embedded CC0 model (see assets/README.md) into a MeshBuilder at
// world position `p`, uniformly scaled by `scale`, yaw-rotated by `rot`.
// Colours come from the model's MTL palette; normals rotate with the model
// (uniform scale leaves normal directions unchanged). All models are baked
// with their base/root at y=0, so scaling keeps them planted on the terrain.
// Material coeff stays 0 (matte) — vegetation/rocks don't catch the fresnel.
static void addModelAt(MeshBuilder& mb, const ModelData& m, Vec3 p, float rot,
                       float scale = 1.0f) {
  Mat4 R = Mat4::rotationY(rot);
  mb.verts.reserve(mb.verts.size() + m.nTris * 3);
  for (uint32_t t = 0; t < m.nTris; t++) {
    for (int k = 0; k < 3; k++) {
      uint32_t vi = m.idx[t * 3 + k];
      Vec3 local{m.pos[vi * 3] * scale, m.pos[vi * 3 + 1] * scale,
                 m.pos[vi * 3 + 2] * scale};
      Vec3 nrm{m.nrm[vi * 3], m.nrm[vi * 3 + 1], m.nrm[vi * 3 + 2]};
      int mid = m.matIds[vi];
      Vec4 col{m.matColors[mid * 3], m.matColors[mid * 3 + 1],
               m.matColors[mid * 3 + 2], 1};
      mb.addVertex(p + R.transformDir(local), col, R.transformDir(nrm));
    }
  }
}

Track Track::build(const std::vector<Vec3>& controlPoints, uint64_t seed) {
  Track tr;
  int N = (int)controlPoints.size();
  tr.sampleCount = 512;

  // --- sample the spline ---
  tr.centerline.resize(tr.sampleCount);
  for (uint32_t j = 0; j < tr.sampleCount; j++) {
    float u = float(j) * N / float(tr.sampleCount);
    tr.centerline[j] = catmullClosed(controlPoints, u);
  }

  // --- cumulative lengths (horizontal arc length; the lap logic's s) ---
  tr.cumLen.assign(tr.sampleCount + 1, 0.0f);
  for (uint32_t i = 0; i < tr.sampleCount; i++) {
    Vec3 d = tr.centerline[(i + 1) % tr.sampleCount] - tr.centerline[i];
    tr.cumLen[i + 1] = tr.cumLen[i] + Vec3{d.x, 0, d.z}.length();
  }
  tr.totalLen = tr.cumLen[tr.sampleCount];

  // --- road elevation profile ---
  // The road climbs and descends along the lap instead of cutting flat
  // through the hills (v2 look: terrain rose right up to a level road and
  // the road "clipped" through them). Waves are functions of s with INTEGER
  // cycles per lap, so the profile is periodic — no jump at the start/finish
  // seam. 3 + 7 + 11 cycles (~380/160/100 m wavelengths), amplitudes
  // 2.2/1.2/0.5 m (max ~3.9 m, max slope ~6.5°): 3-4 crests per lap read
  // clearly without making the road un drivable.
  {
    const float w = 2.0f * kPi / tr.totalLen; // base angular frequency
    auto roadH = [&](float s) {
      return 2.2f * std::sin(s * w * 3.0f + 1.7f) +
             1.2f * std::sin(s * w * 7.0f + 0.4f) +
             0.5f * std::sin(s * w * 11.0f);
    };
    tr.roadY.resize(tr.sampleCount);
    for (uint32_t i = 0; i < tr.sampleCount; i++) {
      tr.roadY[i] = roadH(tr.cumLen[i]);
      tr.centerline[i].y = tr.roadY[i]; // road/curbs/pads/banner/item boxes
                                       // all ride this elevation
    }
  }

  // --- boost pads & item boxes (fractions of total length) ---
  tr.boostPads = {{0.19f * tr.totalLen, 0.235f * tr.totalLen},
                  {0.46f * tr.totalLen, 0.50f * tr.totalLen},
                  {0.60f * tr.totalLen, 0.64f * tr.totalLen}};
  float itemTs[] = {0.30f, 0.55f, 0.85f};
  for (float t : itemTs) {
    tr.itemBoxes.push_back({tr.pointAtS(t * tr.totalLen), t * tr.totalLen, true, 0});
  }
  // (pointAtS needs cumLen — filled above, ok)

  // --- geometry helpers ---
  auto tangentAt = [&](uint32_t i) {
    Vec3 d = tr.centerline[(i + 1) % tr.sampleCount] - tr.centerline[i];
    return d.normalized();
  };
  auto normalAt = [&](uint32_t i) {
    Vec3 t = tangentAt(i);
    return Vec3{-t.z, 0, t.x}; // perpendicular in XZ plane
  };

  MeshBuilder mb;

  // --- track bounding box (ground plane + scenery placement) ---
  float minX = 1e9, maxX = -1e9, minZ = 1e9, maxZ = -1e9;
  for (const auto& p : tr.centerline) {
    minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
    minZ = std::min(minZ, p.z); maxZ = std::max(maxZ, p.z);
  }

  // --- ground: rolling terrain ---
  // v1 was one flat grass quad. The content pass added gentle sine-wave
  // hills; the v2 completion pass makes them clearly visible AND makes the
  // ground follow the road: on the flat plateau (out to halfWidth +
  // kPlateauExtra) the terrain sits kCorridorDepth below roadY (no trench,
  // no z-fighting, deeper than the road's chord sag), smoothstepping to the
  // full rolling hills over kBlendWidth past the plateau — so the road
  // visibly rides up and over the landscape instead of cutting through it,
  // and the terrain mesh can never poke through the road (see the selftest
  // poke-through guard; the old 12 m grid + halfWidth+2 blend start let hill
  // height bleed across the road footprint). Smooth normals from central
  // differences; the outer edge blends into the horizon colour via distance
  // fog.
  {
    const float MARGIN = kTerrainMargin, CELL = kTerrainCell, EPS = 1.0f;
    float x0 = minX - MARGIN, z0 = minZ - MARGIN;
    int nx = (int)std::ceil((maxX + MARGIN - x0) / CELL);
    int nz = (int)std::ceil((maxZ + MARGIN - z0) / CELL);
    // v2 palette ("vivid cartoon sunny"): vivid meadow green
    const Vec4 grass{0.30f, 0.62f, 0.28f, 1};
    auto gh = [&](float x, float z) { return tr.groundHeight(x, z); };
    auto nAt = [&](float x, float z) {
      float dhdx = (gh(x + EPS, z) - gh(x - EPS, z)) / (2 * EPS);
      float dhdz = (gh(x, z + EPS) - gh(x, z - EPS)) / (2 * EPS);
      return Vec3{-dhdx, 1.0f, -dhdz}.normalized();
    };
    std::vector<float> h((nx + 1) * (nz + 1));
    std::vector<Vec3> n((nx + 1) * (nz + 1));
    for (int iz = 0; iz <= nz; iz++) {
      for (int ix = 0; ix <= nx; ix++) {
        float x = x0 + ix * CELL, z = z0 + iz * CELL;
        h[iz * (nx + 1) + ix] = gh(x, z);
        n[iz * (nx + 1) + ix] = nAt(x, z);
      }
    }
    // Quads, winding (d,c,b,a) -> up-normal (verified against road quads).
    for (int iz = 0; iz < nz; iz++) {
      for (int ix = 0; ix < nx; ix++) {
        float x = x0 + ix * CELL, z = z0 + iz * CELL;
        int i00 = iz * (nx + 1) + ix, i10 = i00 + 1,
            i01 = i00 + nx + 1, i11 = i01 + 1;
        Vec3 A{x, h[i00], z}, B{x + CELL, h[i10], z},
            C{x + CELL, h[i11], z + CELL}, D{x, h[i01], z + CELL};
        mb.addQuadSmooth(D, C, B, A, n[i01], n[i11], n[i10], n[i00], grass);
      }
    }
  }

  // --- road ---
  // v2 palette ("vivid cartoon sunny"): warm dark asphalt, vivid curbs
  const Vec4 asphalt{0.19f, 0.19f, 0.23f, 1};
  const Vec4 asphaltAlt{0.23f, 0.23f, 0.27f, 1};
  const Vec4 curbRed{0.82f, 0.24f, 0.20f, 1};
  const Vec4 curbWhite{0.92f, 0.92f, 0.94f, 1};
  const float curbW = 0.7f;
  for (uint32_t i = 0; i < tr.sampleCount; i++) {
    uint32_t j = (i + 1) % tr.sampleCount;
    Vec3 n1 = normalAt(i), n2 = normalAt(j);
    Vec3 L1 = tr.centerline[i] + n1 * tr.halfWidth;
    Vec3 L2 = tr.centerline[j] + n2 * tr.halfWidth;
    Vec3 R1 = tr.centerline[i] - n1 * tr.halfWidth;
    Vec3 R2 = tr.centerline[j] - n2 * tr.halfWidth;
    // road quad (winding verified: normal up)
    mb.addQuad(L1, L2, R2, R1, Vec3{0, 1, 0}, (i / 3) % 2 ? asphaltAlt : asphalt);
    // curbs: strips just outside the road edges (winding: up-normal)
    Vec3 LC1 = tr.centerline[i] + n1 * (tr.halfWidth + curbW);
    Vec3 LC2 = tr.centerline[j] + n2 * (tr.halfWidth + curbW);
    Vec3 RC1 = tr.centerline[i] - n1 * (tr.halfWidth + curbW);
    Vec3 RC2 = tr.centerline[j] - n2 * (tr.halfWidth + curbW);
    Vec4 curbCol = (i / 3) % 2 ? curbWhite : curbRed;
    mb.addQuad(L1, LC1, LC2, L2, Vec3{0, 1, 0}, curbCol);
    mb.addQuad(R1, R2, RC2, RC1, Vec3{0, 1, 0}, curbCol);
  }

  // --- boost pads (bright strips on the road) ---
  const Vec4 padCol{0.97f, 0.75f, 0.20f, 1}; // vivid amber boost pads
  for (const auto& pad : tr.boostPads) {
    for (uint32_t i = 0; i < tr.sampleCount; i++) {
      // segment [cumLen[i], cumLen[i+1]] must overlap [pad.s0, pad.s1]
      if (tr.cumLen[i + 1] <= pad.s0 || tr.cumLen[i] >= pad.s1) continue;
      uint32_t j = (i + 1) % tr.sampleCount;
      Vec3 n1 = normalAt(i), n2 = normalAt(j);
      Vec3 a1 = tr.centerline[i] + n1 * 2.5f, a2 = tr.centerline[i] - n1 * 2.5f;
      Vec3 b1 = tr.centerline[j] + n2 * 2.5f, b2 = tr.centerline[j] - n2 * 2.5f;
      // raise slightly above road
      Vec3 up{0, 0.03f, 0};
      mb.addQuad(a1 + up, b1 + up, b2 + up, a2 + up, Vec3{0, 1, 0}, padCol);
    }
  }

  // --- start/finish checkered line at s=0 ---
  {
    Vec3 c0 = tr.centerline[0];
    Vec3 t0 = tangentAt(0);
    Vec3 n0 = normalAt(0);
    const Vec4 checkW{0.9f, 0.9f, 0.92f, 1};
    const Vec4 checkB{0.1f, 0.1f, 0.1f, 1};
    int cols = 10;
    float cw = (2 * tr.halfWidth) / cols;
    for (int c = 0; c < cols; c++) {
      for (int r = 0; r < 2; r++) {
        float lat0 = -tr.halfWidth + c * cw;
        float lat1 = lat0 + cw;
        float s0 = r * 1.4f, s1 = s0 + 1.4f;
        Vec3 A = c0 + n0 * lat0 + t0 * s0 + Vec3{0, 0.02f, 0};
        Vec3 B = c0 + n0 * lat1 + t0 * s0 + Vec3{0, 0.02f, 0};
        Vec3 C = c0 + n0 * lat1 + t0 * s1 + Vec3{0, 0.02f, 0};
        Vec3 D = c0 + n0 * lat0 + t0 * s1 + Vec3{0, 0.02f, 0};
        // winding: normal up -> same pattern as road quads (A,B,C,D with n along +)
        mb.addQuad(A, B, C, D, Vec3{0, 1, 0}, ((c + r) % 2) ? checkW : checkB);
      }
    }
    // banner: poles + segmented crossbar
    Vec4 poleCol{0.75f, 0.75f, 0.78f, 1};
    Vec3 pL = c0 + n0 * (tr.halfWidth + 2.0f);
    Vec3 pR = c0 - n0 * (tr.halfWidth + 2.0f);
    mb.addBox(pL + Vec3{0, 3, 0}, Vec3{0.18f, 3, 0.18f}, poleCol);
    mb.addBox(pR + Vec3{0, 3, 0}, Vec3{0.18f, 3, 0.18f}, poleCol);
    // crossbar: local X = tangent, Y = up, Z = lateral(normal)
    Mat4 rot;
    rot.m[0] = t0.x; rot.m[1] = t0.y; rot.m[2] = t0.z;
    rot.m[4] = 0;    rot.m[5] = 1;    rot.m[6] = 0;
    rot.m[8] = n0.x; rot.m[9] = n0.y; rot.m[10] = n0.z;
    rot.m[15] = 1;
    Vec4 bannerA{0.85f, 0.2f, 0.15f, 1};
    Vec4 bannerB{0.9f, 0.85f, 0.3f, 1};
    int segs = 8;
    float segW = (2 * (tr.halfWidth + 2.0f)) / segs;
    for (int s = 0; s < segs; s++) {
      float latC = -(tr.halfWidth + 2.0f) + (s + 0.5f) * segW;
      Vec3 center = c0 + n0 * latC + Vec3{0, 5.6f, 0};
      mb.addBox(center, Vec3{0.15f, 0.55f, segW * 0.5f}, (s % 2) ? bannerA : bannerB, rot);
    }
  }

  // (Grandstands removed 2026-12-20: the 52 m purple/green slabs flanking
  //  the start line straddled s=0 and read as confusing walls blocking the
  //  start view. Scenery is now: grass + trees + rocks. See docs/PROGRESS.md.)

  // --- scenery: trees, rocks, grass tufts & plants (real CC0 models) ---
  // Kenney 3D Nature Pack (see assets/README.md), planted on the terrain
  // height so vegetation follows the hills. This pass makes the world feel
  // alive: trees are scaled up ~2-3.4x (clearly bigger than the karts, with
  // per-tree size variation), counts are much higher, and props are spread
  // across the rolling terrain (not just hugging the track) so the elevation
  // reads clearly. Everything stays clear of the road corridor.
  {
    Rng rng(seed);
    const float margin = 150.0f; // scenery spread across the hills
    auto farEnough = [&](Vec3 p) {
      int idx = tr.nearestIndex(p);
      return tr.lateralDistance(p, idx) > tr.halfWidth + 7.0f;
    };
    // trees: alternate Tree_01 / Tree_02, random yaw + size (2.0x-3.4x)
    int placed = 0, tries = 0;
    while (placed < 130 && tries < 1600) {
      tries++;
      Vec3 p{rng.range(minX - margin, maxX + margin), 0,
             rng.range(minZ - margin, maxZ + margin)};
      if (!farEnough(p)) continue;
      float y = tr.groundHeight(p.x, p.z);
      const ModelData& m = (placed % 2) ? tree_model_2 : tree_model_1;
      addModelAt(mb, m, Vec3{p.x, y, p.z}, rng.range(0.0f, 2.0f * kPi),
                 rng.range(2.0f, 3.4f));
      placed++;
    }
    // rocks: three shapes (small, medium, tall), varied scale, scattered
    placed = 0; tries = 0;
    while (placed < 90 && tries < 1200) {
      tries++;
      Vec3 p{rng.range(minX - margin, maxX + margin), 0,
             rng.range(minZ - margin, maxZ + margin)};
      if (!farEnough(p)) continue;
      float y = tr.groundHeight(p.x, p.z);
      const ModelData& m = (placed % 3 == 0) ? rock_model_1
                         : (placed % 3 == 1) ? rock_model_3 : tallrock_model;
      addModelAt(mb, m, Vec3{p.x, y, p.z}, rng.range(0.0f, 2.0f * kPi),
                 rng.range(0.9f, 1.7f));
      placed++;
    }
    // grass tufts + plants lining the trackside band (lush shoulders)
    placed = 0; tries = 0;
    while (placed < 120 && tries < 1500) {
      tries++;
      Vec3 p{rng.range(minX - margin, maxX + margin), 0,
             rng.range(minZ - margin, maxZ + margin)};
      int idx = tr.nearestIndex(p);
      float lat = tr.lateralDistance(p, idx);
      if (lat < tr.halfWidth + 1.5f || lat > tr.halfWidth + 45.0f) continue;
      float y = tr.groundHeight(p.x, p.z);
      const ModelData& m = (placed % 3 == 2) ? plant_model_2
                         : (placed % 3 == 0) ? plant_model_3 : grass_model;
      addModelAt(mb, m, Vec3{p.x, y, p.z}, rng.range(0.0f, 2.0f * kPi),
                 rng.range(0.8f, 1.4f));
      placed++;
    }
    // extra ground props scattered out on the hills (fill the terrain)
    placed = 0; tries = 0;
    while (placed < 90 && tries < 1200) {
      tries++;
      Vec3 p{rng.range(minX - margin, maxX + margin), 0,
             rng.range(minZ - margin, maxZ + margin)};
      if (!farEnough(p)) continue;
      float y = tr.groundHeight(p.x, p.z);
      const ModelData& m = (placed % 3 == 2) ? plant_model_2
                         : (placed % 3 == 0) ? plant_model_3 : grass_model;
      addModelAt(mb, m, Vec3{p.x, y, p.z}, rng.range(0.0f, 2.0f * kPi),
                 rng.range(0.8f, 1.4f));
      placed++;
    }
  }

  tr.worldVerts = mb.verts;
  return tr;
}

// --------------------------------------------------------------------------
// Queries
// --------------------------------------------------------------------------

int Track::nearestIndex(const Vec3& pos) const {
  int best = 0;
  float bestD = 1e30f;
  for (uint32_t i = 0; i < centerline.size(); i++) {
    float dx = pos.x - centerline[i].x;
    float dz = pos.z - centerline[i].z;
    float d = dx * dx + dz * dz;
    if (d < bestD) { bestD = d; best = (int)i; }
  }
  return best;
}

float Track::projectProgress(const Vec3& pos, float prevProgress) const {
  // Continuous (unwrapped) arc length with sub-sample precision: project
  // onto the tangent line through the nearest sample, then pick the wrap
  // (sJ + k*L) closest to prevProgress. Robust against nearest-index
  // flicker at the start/finish seam.
  int j = nearestIndex(pos);
  float sJ = cumLen[j];
  Vec3 t = (centerline[(j + 1) % (int)centerline.size()] - centerline[j]).normalized();
  float sLocal = sJ + (pos - centerline[j]).dot(t);
  float k = std::lround((prevProgress - sLocal) / totalLen);
  return sLocal + float(k) * totalLen;
}

float Track::lateralDistance(const Vec3& pos, int i) const {
  float dx = pos.x - centerline[i].x;
  float dz = pos.z - centerline[i].z;
  return std::sqrt(dx * dx + dz * dz);
}

// Continuous arc-length projection of (x, z) onto the centerline polyline:
// refine the nearest sample onto the two adjacent chords (closest point on
// the polyline). groundHeight needs this so the terrain plateau follows the
// road's OWN chord function — with sample-quantized roadY, terrain mesh
// vertices step between segments (up to ~0.28 m here) and the bilinear
// across a cell can land ABOVE the road chord: "terrain clips through the
// track".
static float projectSRefined(const Track& tr, float x, float z, int i) {
  int n = (int)tr.centerline.size();
  auto chordS = [&](int k, float& sOut) -> float {
    int k2 = (k + 1) % n;
    Vec3 a = tr.centerline[k], b = tr.centerline[k2];
    float dx = b.x - a.x, dz = b.z - a.z;
    float len2 = dx * dx + dz * dz;
    float t = len2 > 1e-9f ? ((x - a.x) * dx + (z - a.z) * dz) / len2 : 0.f;
    t = std::clamp(t, 0.f, 1.f);
    float px = a.x + dx * t, pz = a.z + dz * t;
    float d2 = (x - px) * (x - px) + (z - pz) * (z - pz);
    sOut = tr.cumLen[k] + t * (tr.cumLen[k + 1] - tr.cumLen[k]);
    return d2;
  };
  float sA, sB;
  float dA = chordS((i + n - 1) % n, sA); // chord (i-1, i)
  float dB = chordS(i, sB);               // chord (i, i+1)
  return dA <= dB ? sA : sB;
}

float Track::groundHeight(float x, float z) const {
  // Terrain follows the ROAD elevation on the flat plateau (kCorridorDepth
  // below the road surface — no trench where hills meet the road, no
  // z-fighting, and deeper than the road mesh's max chord sag so terrain
  // can never poke through road quads) and blends out over kBlendWidth to
  // free rolling hills: three sine waves (wavelengths ~155-300 m, combined
  // amplitude <= ~3.5 m) so hills stay clearly visible around the track.
  //
  // The plateau extends to halfWidth + kPlateauExtra (kPlateauExtra >=
  // kTerrainCell * sqrt(2)): with the old halfWidth+2 start and a 12 m grid,
  // cells straddling the blend boundary interpolated between roadY and hill
  // heights (up to ~7 m apart) ACROSS the road footprint — grass poking
  // through asphalt along the whole track. The plateau now guarantees no
  // cell covering the road+curb footprint has an out-of-plateau vertex.
  int idx = nearestIndex(Vec3{x, 0, z});
  float s = projectSRefined(*this, x, z, idx); // continuous along the polyline
  float dt = lateralDistance(Vec3{x, 0, z}, idx);
  float t = std::clamp((dt - (halfWidth + kPlateauExtra)) / kBlendWidth, 0.0f, 1.0f);
  float fade = t * t * (3.0f - 2.0f * t); // smoothstep
  float hills = 1.90f * std::sin(x * 0.034f + 1.3f) * std::cos(z * 0.028f) +
                1.10f * std::sin((x + z) * 0.021f + 0.8f) +
                0.55f * std::cos(x * 0.040f - z * 0.031f);
  // The plateau height IS the road surface's chord function (roadHeightAtS
  // lerps roadY between samples — the same linear interpolation the road
  // mesh uses), kCorridorDepth below it.
  float road = roadHeightAtS(s) - kCorridorDepth;
  return road + (hills - road) * fade;
}

float Track::roadHeightAtS(float s) const {
  // Lerp of the roadY profile between the samples bracketing s (wraps),
  // mirroring pointAtS. cumLen is monotone -> binary search.
  s = std::fmod(s, totalLen);
  if (s < 0) s += totalLen;
  int lo = 0, hi = (int)roadY.size() - 1;
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (cumLen[(size_t)mid] <= s) lo = mid;
    else hi = mid - 1;
  }
  int i = lo;
  int j = (i + 1) % (int)roadY.size();
  float segLen = cumLen[i + 1] - cumLen[i];
  float t = segLen > 1e-4f ? (s - cumLen[i]) / segLen : 0;
  return roadY[i] + (roadY[j] - roadY[i]) * t;
}

float Track::surfaceHeight(const Vec3& pos, float s, float lat) const {
  // What a kart rides on: the road elevation on the road surface, blending
  // to terrain height over ~3 m past the curb so karts never snap between
  // road and hills at the edge.
  float t = std::clamp((lat - (halfWidth + 0.7f)) / 3.0f, 0.0f, 1.0f);
  float fade = t * t * (3.0f - 2.0f * t);
  float road = roadHeightAtS(s);
  return road + (groundHeight(pos.x, pos.z) - road) * fade;
}

Vec3 Track::pointAtS(float s) const {
  s = std::fmod(s, totalLen);
  if (s < 0) s += totalLen;
  // binary search in cumLen
  int lo = 0, hi = (int)centerline.size() - 1;
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (cumLen[mid] <= s) lo = mid;
    else hi = mid - 1;
  }
  int i = lo;
  int j = (i + 1) % (int)centerline.size();
  float segLen = cumLen[i + 1] - cumLen[i];
  float t = segLen > 1e-4f ? (s - cumLen[i]) / segLen : 0;
  return centerline[i] + (centerline[j] - centerline[i]) * t;
}

Vec3 Track::tangentAtS(float s) const {
  s = std::fmod(s, totalLen);
  if (s < 0) s += totalLen;
  int lo = 0, hi = (int)centerline.size() - 1;
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (cumLen[mid] <= s) lo = mid;
    else hi = mid - 1;
  }
  int i = lo;
  int j = (i + 1) % (int)centerline.size();
  return (centerline[j] - centerline[i]).normalized();
}

bool Track::onBoostPad(float s, float lat) const {
  if (lat > halfWidth) return false;
  s = std::fmod(s, totalLen);
  if (s < 0) s += totalLen;
  for (const auto& p : boostPads) {
    if (s >= p.s0 && s <= p.s1) return true;
  }
  return false;
}

int Track::pickupItemBox(const Vec3& pos, float s, float lat) const {
  if (lat > halfWidth) return -1;
  s = std::fmod(s, totalLen);
  if (s < 0) s += totalLen;
  for (int i = 0; i < (int)itemBoxes.size(); i++) {
    if (!itemBoxes[i].available) continue;
    float d = s - itemBoxes[i].s;
    if (d > totalLen * 0.5f) d -= totalLen;
    if (d < -totalLen * 0.5f) d += totalLen;
    if (std::fabs(d) < 2.5f) return i;
  }
  return -1;
}

void Track::updateItems(float dt) {
  for (auto& b : itemBoxes) {
    if (!b.available) {
      b.respawnT -= dt;
      if (b.respawnT <= 0) b.available = true;
    }
  }
}

// --------------------------------------------------------------------------
// Kart mesh (local space: forward = +X, up = +Y, lateral = Z)
// --------------------------------------------------------------------------

std::vector<Vertex> Track::buildKartMesh(Vec4 color) {
  MeshBuilder mb;
  // shadow (fake, opaque dark quad slightly above ground — kept from v1;
  // the model has no shadow of its own)
  {
    Vec4 shadow{0.04f, 0.04f, 0.05f, 1};
    Vec3 a{-1.05f, 0.035f, -0.62f}, b{-1.05f, 0.035f, 0.62f};
    Vec3 c{1.05f, 0.035f, 0.62f}, d{1.05f, 0.035f, -0.62f};
    // winding for up-normal: (a,b,c,d) pattern like road quads
    mb.addQuad(a, b, c, d, Vec3{0, 1, 0}, shadow);
  }
  // Real kart: "Racing Kart" (CC0 — see assets/README.md), embedded at
  // 0.55 scale with the wheels touching y=0. The model ships nose-toward
  // -X (playtest: karts drove backwards), so a 180° yaw is baked in here;
  // the game then rotates by kart yaw and the nose leads.
  //
  // Material roles, by MTL name — with one spatial refinement. The tires
  // share the body-paint material (Grey_-_40), so a material-only mapping
  // paints the tires in the kart colour (the v1.1 look). In baked coords
  // the body paint sits at |z| <= 0.37 and the tires at |z| >= 0.47 — a
  // clean gap (the Grey_-_80 hubs are entirely |z| >= 0.46) — so |z| > 0.42
  // marks the wheel zone (rotationY(kPi) preserves |z|, so the test runs on
  // baked coords before the flip):
  //   Grey_-_40, |z| <= 0.42  body paint  -> kart colour    (fresnel 0.55)
  //   Grey_-_40, |z| >  0.42  tires       -> dark rubber    (fresnel 0.20)
  //   Grey_-_80               wheel hubs  -> bright steel   (fresnel 0.85)
  //   Grey_-_60               chassis     -> grey steel     (fresnel 0.80)
  //   Grey_-_20               wing trim   -> darker shade   (fresnel 0.50)
  //   Blue                    accent      -> from the model palette
  const ModelData& m = kart_model;
  auto matId = [&](const char* name) -> int {
    for (uint32_t i = 0; i < m.nMats; i++)
      if (std::strcmp(m.matNames[i], name) == 0) return (int)i;
    return -1;
  };
  const int iBody = matId("Grey_-_40"), iWing = matId("Grey_-_20"),
            iChassis = matId("Grey_-_60"), iWheel = matId("Grey_-_80");
  const Vec4 tire{0.10f, 0.10f, 0.12f, 1};
  const Vec4 hub{0.50f, 0.52f, 0.56f, 1};
  const Vec4 steel{0.33f, 0.34f, 0.38f, 1};
  const Mat4 face = Mat4::rotationY(kPi); // model faces -X; flip to +X
  for (uint32_t t = 0; t < m.nTris; t++) {
    for (int k = 0; k < 3; k++) {
      uint32_t vi = m.idx[t * 3 + k];
      int mid = m.matIds[vi];
      bool wheelZone = std::fabs(m.pos[vi * 3 + 2]) > 0.42f;
      Vec4 col;
      float mat;
      if (mid == iBody) {
        if (wheelZone) {
          col = tire; mat = 0.20f; // tires: dark matte rubber
        } else {
          col = color; mat = 0.55f; // body paint: the kart colour
        }
      } else if (mid == iWheel) {
        col = hub; mat = 0.85f; // hub caps: bright steel, catches the rim
      } else if (mid == iChassis) {
        col = steel; mat = 0.8f;
      } else if (mid == iWing) {
        col = Vec4{color.x * 0.5f, color.y * 0.5f, color.z * 0.5f, 1};
        mat = 0.5f;
      } else { // accent (Blue) — straight from the model palette
        col = Vec4{m.matColors[mid * 3], m.matColors[mid * 3 + 1],
                   m.matColors[mid * 3 + 2], 1};
        mat = 0.55f;
      }
      Vec3 p{m.pos[vi * 3], m.pos[vi * 3 + 1], m.pos[vi * 3 + 2]};
      Vec3 n{m.nrm[vi * 3], m.nrm[vi * 3 + 1], m.nrm[vi * 3 + 2]};
      mb.addVertex(face.transformDir(p), col, face.transformDir(n), mat);
    }
  }
  return mb.verts;
}

std::vector<Vertex> Track::buildItemBoxMesh() {
  MeshBuilder mb;
  // glowing cyan cube (centered at origin; model matrix places it)
  mb.addBox(Vec3{0, 0, 0}, Vec3{0.42f, 0.42f, 0.42f}, Vec4{0.22f, 0.82f, 0.92f, 1});
  // white core stripe
  mb.addBox(Vec3{0, 0, 0}, Vec3{0.44f, 0.12f, 0.12f}, Vec4{0.95f, 0.95f, 0.98f, 1});
  return mb.verts;
}

} // namespace nk