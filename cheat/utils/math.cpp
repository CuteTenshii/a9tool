#include "math.h"
#include <cmath>

float math::length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

float math::distance(const Vec3& a, const Vec3& b) {
    return length({ a.x - b.x, a.y - b.y, a.z - b.z });
}
