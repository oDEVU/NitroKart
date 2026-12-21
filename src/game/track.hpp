// track.hpp — circuit definition, spline centerline, world geometry.
// Pure CPU-side data + geometry; no SDL/Vulkan here (testable headlessly).
#pragma once

#include <vector>
#include <cstdint>
#include "../math/math.hpp"
#include "../engine/mesh.hpp"

namespace nk {

struct Track {
  // Centerline: closed loop of N points (Catmull-Rom through control points).
  std::vector<Vec3> centerline;   // N points; y = road elevation at the sample
  std::vector<float> cumLen;      // N+1 entries; cumLen[i] = horizontal arc length to point i
  std::vector<float> roadY;       // N entries; road elevation profile along s
  float totalLen = 0;
  float halfWidth = 7.0f;         // road half width
  uint32_t sampleCount = 512;

  struct BoostPad { float s0, s1; };
  struct ItemBox {
    Vec3 pos;
    float s;
    bool available = true;
    float respawnT = 0;
  };
  std::vector<BoostPad> boostPads;
  std::vector<ItemBox> itemBoxes;

  // All static world geometry (road, curbs, pads, start line, scenery,
  // grandstands, banner) merged into one vertex list -> one GPU mesh.
  std::vector<Vertex> worldVerts;

  // Builds the track from control points (closed Catmull-Rom) + scenery.
  static Track build(const std::vector<Vec3>& controlPoints, uint64_t seed = 1234);

  // --- queries ---
  // Nearest centerline point (full scan; N ~ 512, cheap).
  int nearestIndex(const Vec3& pos) const;
  // Continuous progress s in [0, totalLen): picks the wrap candidate
  // closest to `prevProgress` so s is continuous across the start line.
  float projectProgress(const Vec3& pos, float prevProgress) const;
  // Lateral distance from the centerline at index i.
  float lateralDistance(const Vec3& pos, int i) const;

  // Terrain height at (x, z): follows the road elevation inside the track
  // corridor (2 cm below the road surface — no trench, no z-fighting) and
  // blends out to free rolling hills. Used to plant scenery and to
  // tessellate the ground mesh.
  float groundHeight(float x, float z) const;
  // Road elevation at arc length s (lerp of the roadY profile; wraps).
  float roadHeightAtS(float s) const;
  // What a kart rides on: road elevation on the road surface, blending to
  // terrain height over ~3 m past the curb (no snapping at the edge).
  float surfaceHeight(const Vec3& pos, float s, float lat) const;
  // Point on the centerline at arc length s (wraps; includes elevation).
  Vec3 pointAtS(float s) const;
  // Tangent (heading) at arc length s.
  Vec3 tangentAtS(float s) const;
  // True if s is inside a boost pad (and lateral within road).
  bool onBoostPad(float s, float lat) const;
  // Item box pickup test for a kart at (pos, s, lat).
  int pickupItemBox(const Vec3& pos, float s, float lat) const; // index or -1
  // Advance item box respawn timers.
  void updateItems(float dt);

  // Kart mesh for player color (built once per color).
  static std::vector<Vertex> buildKartMesh(Vec4 color);
  // Item box mesh (cyan glowing cube).
  static std::vector<Vertex> buildItemBoxMesh();

  // Default circuit control points (a fun ~1km loop).
  static std::vector<Vec3> defaultControlPoints();
};

} // namespace nk