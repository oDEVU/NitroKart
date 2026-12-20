// track.cpp — circuit construction: spline, road, curbs, pads, scenery.
#include "track.hpp"
#include <cmath>
#include <algorithm>

namespace nk {

std::vector<Vec3> Track::defaultControlPoints() {
  // Flat circuit on the XZ plane (Y = up).
  return {
      {0, 0, 0},     {260, 0, 0},   {350, 0, 80},  {330, 0, 200},
      {220, 0, 260}, {80, 0, 240},  {-10, 0, 160}, {-70, 0, 90},
      {-10, 0, 20},
  };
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

  // --- cumulative lengths ---
  tr.cumLen.assign(tr.sampleCount + 1, 0.0f);
  for (uint32_t i = 0; i < tr.sampleCount; i++) {
    Vec3 d = tr.centerline[(i + 1) % tr.sampleCount] - tr.centerline[i];
    tr.cumLen[i + 1] = tr.cumLen[i] + d.length();
  }
  tr.totalLen = tr.cumLen[tr.sampleCount];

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

  // --- ground plane (grass) ---
  // v1 had no ground at all: the track floated on sky colour. One big quad
  // under everything fixes that. It sits 2 cm below the road/curbs/pads (no
  // z-fighting), and distance fog blends its far edge into the horizon
  // colour, so the plane edge is never visible.
  {
    float cx = (minX + maxX) * 0.5f, cz = (minZ + maxZ) * 0.5f;
    float half = std::max(maxX - minX, maxZ - minZ) * 0.5f + 1000.0f;
    const float gy = -0.02f;
    const Vec4 grass{0.15f, 0.40f, 0.18f, 1};
    Vec3 p0{cx - half, gy, cz - half}, p1{cx + half, gy, cz - half},
        p2{cx + half, gy, cz + half}, p3{cx - half, gy, cz + half};
    // winding: up-normal, same (a,b,c,d) pattern as the road quads
    mb.addQuad(p0, p3, p2, p1, Vec3{0, 1, 0}, grass);
  }

  // --- road ---
  const Vec4 asphalt{0.13f, 0.13f, 0.16f, 1};
  const Vec4 asphaltAlt{0.16f, 0.16f, 0.19f, 1};
  const Vec4 curbRed{0.80f, 0.14f, 0.12f, 1};
  const Vec4 curbWhite{0.88f, 0.88f, 0.90f, 1};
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
  const Vec4 padCol{0.95f, 0.72f, 0.18f, 1};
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

  // --- scenery: trees & rocks outside the track ---
  {
    Rng rng(seed);
    float margin = 55.0f;
    auto farEnough = [&](Vec3 p) {
      int idx = tr.nearestIndex(p);
      return tr.lateralDistance(p, idx) > tr.halfWidth + 7.0f;
    };
    // trees
    int placed = 0, tries = 0;
    while (placed < 42 && tries < 400) {
      tries++;
      Vec3 p{rng.range(minX - margin, maxX + margin), 0, rng.range(minZ - margin, maxZ + margin)};
      if (!farEnough(p)) continue;
      float trunkH = rng.range(1.0f, 1.6f);
      mb.addBox(p + Vec3{0, trunkH * 0.5f, 0}, Vec3{0.16f, trunkH * 0.5f, 0.16f},
                Vec4{0.32f, 0.20f, 0.10f, 1});
      float r = rng.range(1.4f, 2.2f);
      float h = rng.range(2.6f, 4.2f);
      Vec4 green{rng.range(0.14f, 0.22f), rng.range(0.42f, 0.55f), rng.range(0.16f, 0.24f), 1};
      mb.addCone(p + Vec3{0, trunkH, 0}, r, h, Vec3{0, 1, 0}, green, 7);
      placed++;
    }
    // rocks
    placed = 0; tries = 0;
    while (placed < 26 && tries < 300) {
      tries++;
      Vec3 p{rng.range(minX - margin, maxX + margin), 0, rng.range(minZ - margin, maxZ + margin)};
      if (!farEnough(p)) continue;
      float rx = rng.range(0.4f, 1.1f), ry = rng.range(0.3f, 0.7f), rz = rng.range(0.4f, 1.0f);
      float a = rng.range(0, 2 * kPi), b = rng.range(-0.4f, 0.4f);
      Mat4 rot = Mat4::rotationY(a) * Mat4::rotationX(b);
      float shade = rng.range(0.34f, 0.46f);
      mb.addBox(p + Vec3{0, ry * 0.5f, 0}, Vec3{rx, ry * 0.5f, rz},
                Vec4{shade, shade, shade * 1.05f, 1}, rot);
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
  // shadow (fake, opaque dark quad slightly above ground)
  {
    Vec4 shadow{0.04f, 0.04f, 0.05f, 1};
    Vec3 a{-1.05f, 0.035f, -0.62f}, b{-1.05f, 0.035f, 0.62f};
    Vec3 c{1.05f, 0.035f, 0.62f}, d{1.05f, 0.035f, -0.62f};
    // winding for up-normal: (a,b,c,d) pattern like road quads
    mb.addQuad(a, b, c, d, Vec3{0, 1, 0}, shadow);
  }
  // body
  mb.addBox(Vec3{0, 0.42f, 0}, Vec3{0.95f, 0.22f, 0.5f}, color);
  // spoiler (darker shade)
  Vec4 dark{color.x * 0.55f, color.y * 0.55f, color.z * 0.55f, 1};
  mb.addBox(Vec3{-0.88f, 0.66f, 0}, Vec3{0.07f, 0.16f, 0.46f}, dark);
  // driver head (white helmet)
  mb.addBox(Vec3{0.05f, 0.88f, 0}, Vec3{0.17f, 0.17f, 0.17f}, Vec4{0.88f, 0.88f, 0.9f, 1});
  // wheels: cylinders along Z (axle), 4 corners
  Vec4 tire{0.10f, 0.10f, 0.11f, 1};
  Vec3 axleZ{0, 0, 1};
  for (float sx : {-0.62f, 0.62f}) {
    for (float sz : {-0.55f, 0.55f}) {
      mb.addCylinder(Vec3{sx, 0.32f, sz}, 0.32f, 0.13f, axleZ, tire, 10);
    }
  }
  return mb.verts;
}

std::vector<Vertex> Track::buildItemBoxMesh() {
  MeshBuilder mb;
  // glowing cyan cube (centered at origin; model matrix places it)
  mb.addBox(Vec3{0, 0, 0}, Vec3{0.42f, 0.42f, 0.42f}, Vec4{0.25f, 0.78f, 0.88f, 1});
  // white core stripe
  mb.addBox(Vec3{0, 0, 0}, Vec3{0.44f, 0.12f, 0.12f}, Vec4{0.95f, 0.95f, 0.98f, 1});
  return mb.verts;
}

} // namespace nk