// mesh.hpp — CPU-side mesh building + GPU mesh handle.
#pragma once

#include <vulkan/vulkan.h>
#include <vector>
#include <cstdint>
#include <cmath>
#include "../math/math.hpp"

namespace nk {

// Scene vertex: 44 bytes, matches scene.vert layout.
// `mat` = stylized material coefficient (0 = matte paint/terrain, up to 1 =
// polished metal); the fragment shader uses it to scale a fresnel rim so
// kart paint/wheels catch light differently from road/grass.
struct Vertex {
  float pos[3];
  float color[4];
  float normal[3];
  float mat;
};
static_assert(sizeof(Vertex) == 44);

// Static mesh data embedded from an external (CC0) OBJ model at build time
// (tools/obj2h.cjs). Indexed triangle soup; per-vertex material id selects
// a colour from matColors (MTL Kd). See assets/README.md for sources.
struct ModelData {
  uint32_t nVerts, nTris, nMats;
  const float* pos;            // nVerts * 3
  const float* nrm;            // nVerts * 3, unit length
  const unsigned char* matIds; // nVerts
  const unsigned int* idx;     // nTris * 3
  const char* const* matNames; // nMats
  const float* matColors;      // nMats * 3
};

// HUD vertex: 40 bytes, matches hud.vert layout.
struct HudVertex {
  float pos[2]; // NDC
  float uv[2];  // atlas UV
  float color[4];
};
static_assert(sizeof(HudVertex) == 32);

// GPU-side mesh handle.
struct Mesh {
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  uint32_t vertexCount = 0;
  bool valid() const { return buffer != VK_NULL_HANDLE; }
};

// Rotation matrix mapping unit vector `from` onto unit vector `to`
// (Rodrigues; handles the antiparallel case with a 180-degree flip).
Mat4 rotationFromUnitVectors(Vec3 from, Vec3 to);

// Builds triangle-soup geometry with explicit or computed normals.
class MeshBuilder {
public:
  std::vector<Vertex> verts;

  void addVertex(Vec3 p, Vec4 c, Vec3 n, float mat = 0.0f) {
    verts.push_back({{p.x, p.y, p.z}, {c.x, c.y, c.z, c.w}, {n.x, n.y, n.z}, mat});
  }

  // Quad with one shared normal. Winding: (a,b,c),(a,c,d).
  void addQuad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 normal, Vec4 color) {
    addVertex(a, color, normal);
    addVertex(b, color, normal);
    addVertex(c, color, normal);
    addVertex(a, color, normal);
    addVertex(c, color, normal);
    addVertex(d, color, normal);
  }

  // Quad with per-vertex normals (smooth surfaces).
  void addQuadSmooth(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 na, Vec3 nb,
                     Vec3 nc, Vec3 nd, Vec4 color) {
    addVertex(a, color, na);
    addVertex(b, color, nb);
    addVertex(c, color, nc);
    addVertex(a, color, na);
    addVertex(c, color, nc);
    addVertex(d, color, nd);
  }

  // Triangle with computed face normal (flat shading).
  void addTriangleFlat(Vec3 a, Vec3 b, Vec3 c, Vec4 color) {
    Vec3 n = (b - a).cross(c - a).normalized();
    addVertex(a, color, n);
    addVertex(b, color, n);
    addVertex(c, color, n);
  }

  // Axis-aligned-ish box: center, half-extents, color, optional rotation.
  void addBox(Vec3 center, Vec3 half, Vec4 color, const Mat4& rot = Mat4::identity()) {
    // For each face normal n, pick tangent u,v with cross(u,v) = n.
    static const Vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                                    {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const Vec3 tangents[6][2] = {
        {{0, 1, 0}, {0, 0, 1}}, {{0, 0, 1}, {0, 1, 0}}, {{0, 0, 1}, {1, 0, 0}},
        {{1, 0, 0}, {0, 0, 1}}, {{1, 0, 0}, {0, 1, 0}}, {{0, 1, 0}, {1, 0, 0}}};
    for (int f = 0; f < 6; f++) {
      Vec3 n = normals[f];
      Vec3 u = tangents[f][0], v = tangents[f][1];
      float eu = std::fabs(u.x) * half.x + std::fabs(u.y) * half.y + std::fabs(u.z) * half.z;
      float ev = std::fabs(v.x) * half.x + std::fabs(v.y) * half.y + std::fabs(v.z) * half.z;
      Vec3 rn = rot.transformDir(n);
      Vec3 A = center + rot.transformDir(u * -eu + v * -ev);
      Vec3 B = center + rot.transformDir(u * eu + v * -ev);
      Vec3 C = center + rot.transformDir(u * eu + v * ev);
      Vec3 D = center + rot.transformDir(u * -eu + v * ev);
      addQuad(A, B, C, D, rn, color);
    }
  }

  // Cylinder around `axis` (unit vector), radius r, half-height hh, centered.
  // Side quads get radial normals; caps get axis normals.
  void addCylinder(Vec3 center, float r, float hh, Vec3 axis, Vec4 color, int segs) {
    Mat4 rot = rotationFromUnitVectors(Vec3{0, 1, 0}, axis);
    // ring point i at height y: returns (world position, radial normal)
    auto rp = [&](int i, float y) {
      float th = 2.0f * kPi * float(i) / float(segs);
      Vec3 local{r * std::cos(th), y, r * std::sin(th)};
      Vec3 world = rot.transformDir(local);
      Vec3 n = rot.transformDir(Vec3{std::cos(th), 0, std::sin(th)});
      return std::make_pair(center + world, n);
    };
    for (int i = 0; i < segs; i++) {
      auto [a, na] = rp(i, -hh);
      auto [b, nb] = rp(i, hh);
      auto [c, nc] = rp((i + 1) % segs, hh);
      auto [d, nd] = rp((i + 1) % segs, -hh);
      addQuadSmooth(a, b, c, d, na, nb, nc, nd, color);
    }
    // caps (fan around center, axis normals)
    Vec3 topN = rot.transformDir(Vec3{0, 1, 0});
    Vec3 botN = rot.transformDir(Vec3{0, -1, 0});
    Vec3 topC = center + topN * hh;
    Vec3 botC = center + botN * hh;
    for (int i = 0; i < segs; i++) {
      auto [a, _] = rp(i, hh);
      auto [b, __] = rp((i + 1) % segs, hh);
      addTriangleFlat(topC, b, a, color); // +axis facing
      auto [c, ___] = rp(i, -hh);
      auto [d, ____] = rp((i + 1) % segs, -hh);
      addTriangleFlat(botC, c, d, color); // -axis facing
    }
  }

  // Cone: base ring at `center` plane (perpendicular to `up`), apex at
  // center + up*height. Flat-shaded sides.
  void addCone(Vec3 center, float r, float height, Vec3 up, Vec4 color, int segs) {
    Mat4 rot = rotationFromUnitVectors(Vec3{0, 1, 0}, up);
    Vec3 apex = center + rot.transformDir(Vec3{0, height, 0});
    auto ringPoint = [&](int i) {
      float th = 2.0f * kPi * float(i) / float(segs);
      Vec3 local{r * std::cos(th), 0, r * std::sin(th)};
      return center + rot.transformDir(local);
    };
    for (int i = 0; i < segs; i++) {
      Vec3 a = ringPoint(i), b = ringPoint((i + 1) % segs);
      addTriangleFlat(a, apex, b, color); // outward sides
      addTriangleFlat(center, b, a, color); // bottom cap (-up)
    }
  }
};

} // namespace nk