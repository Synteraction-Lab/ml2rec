// Positions, rotations and poses, as OpenXR has them: right-handed, in metres. T_a_b maps b into a.
#pragma once

#include <limits>

namespace ml2rec {

struct Vec3f {
  float x = 0, y = 0, z = 0;
};
struct Quatf {
  float x = 0, y = 0, z = 0, w = 1;
};

struct Pose {
  Vec3f position;
  Quatf orientation;
  // All NaN.
  static constexpr Pose unknown() {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    return {{nan, nan, nan}, {nan, nan, nan, nan}};
  }
};

// The pose's -Z axis: OpenXR looks down it.
inline Vec3f forward(const Quatf& q) {
  return {-(2 * (q.x * q.z + q.w * q.y)), -(2 * (q.y * q.z - q.w * q.x)),
          -(1 - 2 * (q.x * q.x + q.y * q.y))};
}

inline Vec3f rotate(const Quatf& q, const Vec3f& v) {
  // v + 2w (u x v) + 2 u x (u x v), with u the quaternion's vector part.
  const Vec3f t{2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z),
                2 * (q.x * v.y - q.y * v.x)};
  return {v.x + q.w * t.x + (q.y * t.z - q.z * t.y), v.y + q.w * t.y + (q.z * t.x - q.x * t.z),
          v.z + q.w * t.z + (q.x * t.y - q.y * t.x)};
}

inline Quatf multiply(const Quatf& a, const Quatf& b) {
  return {
      a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
      a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// T_a_c = T_a_b * T_b_c.
inline Pose compose(const Pose& ab, const Pose& bc) {
  const Vec3f p = rotate(ab.orientation, bc.position);
  return {{ab.position.x + p.x, ab.position.y + p.y, ab.position.z + p.z},
          multiply(ab.orientation, bc.orientation)};
}

inline Pose inverse(const Pose& p) {
  const Quatf q{-p.orientation.x, -p.orientation.y, -p.orientation.z, p.orientation.w};
  const Vec3f t = rotate(q, p.position);
  return {{-t.x, -t.y, -t.z}, q};
}

}  // namespace ml2rec
