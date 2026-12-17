// mesh.cpp — MeshBuilder helpers that need an out-of-line definition.
#include "mesh.hpp"

namespace nk {

Mat4 rotationFromUnitVectors(Vec3 from, Vec3 to) {
  from = from.normalized();
  to = to.normalized();
  float d = from.dot(to);
  if (d < -0.999999f) {
    // antiparallel: rotate 180 degrees about any perpendicular axis
    Vec3 perp = std::fabs(from.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    Vec3 axis = from.cross(perp).normalized();
    // 180-degree rotation: R = 2*axis*axis^T - I
    Mat4 r;
    float ax = axis.x, ay = axis.y, az = axis.z;
    r.m[0] = 2 * ax * ax - 1; r.m[1] = 2 * ax * ay;     r.m[2] = 2 * ax * az;
    r.m[4] = 2 * ax * ay;     r.m[5] = 2 * ay * ay - 1; r.m[6] = 2 * ay * az;
    r.m[8] = 2 * ax * az;     r.m[9] = 2 * ay * az;     r.m[10] = 2 * az * az - 1;
    r.m[15] = 1;
    return r;
  }
  Vec3 c = from.cross(to);
  float C = 1.0f / (1.0f + d);
  // R = I + [c]x + C [c]x^2   (Rodrigues, unit vectors)
  float cx = c.x, cy = c.y, cz = c.z;
  float x2 = cx * cx, y2 = cy * cy, z2 = cz * cz;
  float xy = cx * cy, xz = cx * cz, yz = cy * cz;
  Mat4 r;
  r.m[0] = 1 - C * (y2 + z2);
  r.m[1] = C * xy + cz;
  r.m[2] = C * xz - cy;
  r.m[4] = C * xy - cz;
  r.m[5] = 1 - C * (x2 + z2);
  r.m[6] = C * yz + cx;
  r.m[8] = C * xz + cy;
  r.m[9] = C * yz - cx;
  r.m[10] = 1 - C * (x2 + y2);
  r.m[15] = 1;
  return r;
}

} // namespace nk