// track.hpp — circuit definition, spline centerline, world geometry.
// Pure CPU-side data + geometry; no SDL/Vulkan here (testable headlessly).
#pragma once

#include <vector>
#include <cstdint>
#include "../math/math.hpp"
#include "../engine/mesh.hpp"

namespace nk {

// A named circuit for the title-screen course picker (B1). Index 0 is the
// original circuit; the rest are distinct layouts (fast oval sprint, long
// flowing circuit, technical loop). Every layout is validated by --selftest
// (length / curvature / elevation / poke-through guards) before it ships.
struct TrackLayout {
  const char* name;
  std::vector<Vec3> controlPoints; // closed Catmull-Rom loop (XZ plane)
};

struct Track {
  // Centerline: closed loop of N points (Catmull-Rom through control points).
  std::vector<Vec3> centerline;   // N points; y = road elevation at the sample
  std::vector<float> cumLen;      // N+1 entries; cumLen[i] = horizontal arc length to point i
  std::vector<float> roadY;       // N entries; road elevation profile along s
  float totalLen = 0;
  float halfWidth = 7.0f;         // road half width
  uint32_t sampleCount = 512;

  // Terrain tessellation parameters — shared by Track::build (mesh) and the
  // selftest poke-through guard, so the guard measures the real grid.
  static constexpr float kTerrainCell = 6.0f;    // grid cell size (m)
  static constexpr float kTerrainMargin = 300.0f; // terrain spread past track bbox
  // Flat road-plateau half-width beyond the centerline: groundHeight follows
  // roadY (kCorridorDepth below) out to halfWidth + kPlateauExtra, then
  // smoothsteps to the rolling hills over kBlendWidth. kPlateauExtra must be
  // >= kTerrainCell * sqrt(2) so no grid cell straddles the blend boundary
  // while also covering the road+curb footprint — that straddle is what let
  // hill height bleed onto the road ("terrain clips through the track").
  static constexpr float kPlateauExtra = 8.0f;
  static constexpr float kBlendWidth = 16.0f;
  // Corridor depth: terrain sits this far below the road surface on the
  // plateau — deeper than the road mesh's max chord sag (~3.4 cm at the
  // tightest corner), so terrain can never poke through road quads.
  static constexpr float kCorridorDepth = 0.05f;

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

  // Terrain height at (x, z): follows the road elevation on the flat plateau
  // (kCorridorDepth below the road surface — no trench, no z-fighting, and
  // deeper than the road's chord sag so terrain never pokes through) and
  // smoothsteps out to free rolling hills past halfWidth + kPlateauExtra.
  // Used to plant scenery and to tessellate the ground mesh.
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
  // All selectable circuits for the course picker (index 0 = default).
  static const std::vector<TrackLayout>& layouts();
  static int layoutCount() { return (int)layouts().size(); }
};

} // namespace nk