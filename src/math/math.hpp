// math.hpp — minimal 3D math for NITRO KART (column-major mat4, GL/Vulkan
// conventions). Header-only, no dependencies beyond <cmath>.
#pragma once

#include <cmath>
#include <cstdint>
#include <algorithm>

namespace nk {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr float kRad2Deg = 180.0f / kPi;

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

inline float normalizeAngle(float a) {
  // wrap to (-pi, pi]
  while (a > kPi) a -= 2.0f * kPi;
  while (a <= -kPi) a += 2.0f * kPi;
  return a;
}

struct Vec2 {
  float x = 0, y = 0;
  Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
  Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
  Vec2 operator*(float s) const { return {x * s, y * s}; }
  float dot(Vec2 o) const { return x * o.x + y * o.y; }
  float length() const { return std::sqrt(dot(*this)); }
};

struct Vec3 {
  float x = 0, y = 0, z = 0;
  Vec3 operator+(Vec3 o) const { return {x + o.x, y + o.y, z + o.z}; }
  Vec3 operator-(Vec3 o) const { return {x - o.x, y - o.y, z - o.z}; }
  Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
  Vec3 operator*(Vec3 o) const { return {x * o.x, y * o.y, z * o.z}; }
  Vec3& operator+=(Vec3 o) { x += o.x; y += o.y; z += o.z; return *this; }
  Vec3 operator-() const { return {-x, -y, -z}; }
  float dot(Vec3 o) const { return x * o.x + y * o.y + z * o.z; }
  Vec3 cross(Vec3 o) const {
    return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
  }
  float length() const { return std::sqrt(dot(*this)); }
  float lengthSq() const { return dot(*this); }
  Vec3 normalized() const {
    float l = length();
    return l > 1e-6f ? Vec3{x / l, y / l, z / l} : Vec3{0, 0, 0};
  }
  bool isFinite() const {
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
  }
};

struct Vec4 {
  float x = 0, y = 0, z = 0, w = 0;
  Vec4 operator+(Vec4 o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
  Vec4 operator*(float s) const { return {x * s, y * s, z * s, w * s}; }
};

// Column-major 4x4 matrix: m[col * 4 + row].
// Multiplication C = A * B means "apply B first, then A" (C*v = A*(B*v)).
struct Mat4 {
  float m[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  static Mat4 identity() {
    Mat4 r;
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
  }

  static Mat4 translation(const Vec3& t) {
    Mat4 r = identity();
    r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z;
    return r;
  }

  // Rotation about +Y by `angle` that maps +X to (cos a, 0, sin a).
  // (Right-handed, Y up; yaw increases turn toward +Z = "right" of +X.)
  static Mat4 rotationY(float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    Mat4 r;
    r.m[0] = c;  r.m[2] = s;
    r.m[8] = -s; r.m[10] = c;
    r.m[5] = 1.0f; r.m[15] = 1.0f;
    return r;
  }

  static Mat4 rotationX(float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    Mat4 r = identity();
    r.m[5] = c;  r.m[6] = -s;
    r.m[9] = s;  r.m[10] = c;
    return r;
  }

  static Mat4 scale(const Vec3& s) {
    Mat4 r;
    r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z; r.m[15] = 1.0f;
    return r;
  }

  // C = A * B (true matrix product, NOT transposed):
  // C[row][col] = sum_k A[row][k] * B[k][col], with A[r][c] stored at m[c*4+r].
  Mat4 operator*(const Mat4& o) const {
    Mat4 r;
    for (int col = 0; col < 4; col++) {
      for (int row = 0; row < 4; row++) {
        float sum = 0;
        for (int k = 0; k < 4; k++) sum += m[k * 4 + row] * o.m[col * 4 + k];
        r.m[col * 4 + row] = sum;
      }
    }
    return r;
  }

  Vec3 transformPoint(const Vec3& p) const {
    float ox = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float oy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float oz = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
    float ow = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (std::fabs(ow) > 1e-6f) { ox /= ow; oy /= ow; oz /= ow; }
    return {ox, oy, oz};
  }

  Vec3 transformDir(const Vec3& p) const {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z,
            m[1] * p.x + m[5] * p.y + m[9] * p.z,
            m[2] * p.x + m[6] * p.y + m[10] * p.z};
  }

  // Perspective projection (fovY radians, aspect = w/h), Vulkan convention.
  //
  // Vulkan's clip/NDC space is right-handed with +y pointing DOWN the screen
  // (framebuffer origin is top-left), unlike OpenGL's +y-up NDC. World "up"
  // (+y) must therefore map to clip -y (screen top): the Y scale is negated.
  // (With the old GL-style +f here, the whole scene rendered upside down.)
  //
  // Depth keeps the GL-style [-1,1] NDC range: the viewport's minDepth/maxDepth
  // (0..1) remap it to framebuffer depth [0,1], so near->0, far->1 as usual.
  static Mat4 perspective(float fovY, float aspect, float zNear, float zFar) {
    float f = 1.0f / std::tan(fovY * 0.5f);
    Mat4 r;
    r.m[0] = f / aspect;
    r.m[5] = -f; // Vulkan: +y clip = down the screen (GL used +f)
    r.m[10] = (zFar + zNear) / (zNear - zFar);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * zFar * zNear) / (zNear - zFar);
    return r;
  }

  // standard GL look-at
  static Mat4 lookAt(const Vec3& eye, const Vec3& target, const Vec3& up) {
    Vec3 z = (eye - target).normalized();
    Vec3 x = up.cross(z).normalized();
    Vec3 y = z.cross(x);
    Mat4 r;
    r.m[0] = x.x; r.m[1] = y.x; r.m[2] = z.x; r.m[3] = 0;
    r.m[4] = x.y; r.m[5] = y.y; r.m[6] = z.y; r.m[7] = 0;
    r.m[8] = x.z; r.m[9] = y.z; r.m[10] = z.z; r.m[11] = 0;
    r.m[12] = -x.dot(eye); r.m[13] = -y.dot(eye); r.m[14] = -z.dot(eye); r.m[15] = 1;
    return r;
  }
};

// Deterministic RNG (xorshift64*) for reproducible scenery placement.
struct Rng {
  uint64_t s = 0x243F6A8885A30843ull;
  explicit Rng(uint64_t seed = 12345) : s(seed ? seed : 1) {}
  uint64_t next() {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 2685821657736338761ull;
  }
  float uniform() { return (next() >> 11) * (1.0f / 9007199254740992.0f); } // [0,1)
  float range(float lo, float hi) { return lo + (hi - lo) * uniform(); }
};

} // namespace nk