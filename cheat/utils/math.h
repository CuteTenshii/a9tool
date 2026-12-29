#pragma once

struct Vec2 { float x, y; };
struct Vec3 { float x, y, z; };

namespace math {

    float distance(const Vec3& a, const Vec3& b);

} // namespace math
