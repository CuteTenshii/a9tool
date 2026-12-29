#include "camera_pose.h"
#include <atomic>
#include <cmath>

namespace {

constexpr float kMinDepth = 1.0f;

std::atomic<float> s_aspect{16.0f / 9.0f};

struct Axes { Vec3 right, forward, up; };

float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Axes axes_of(const float (&q)[4]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)},
            {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)},
            {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}};
}

} // namespace

void game::set_screen_aspect(float aspect) {
    if (aspect > 0.0f) s_aspect.store(aspect, std::memory_order_relaxed);
}

bool game::project(const CameraPose& pose, const Vec3& world, Vec2& out) {
    const Axes  axes = axes_of(pose.rotation);
    const Vec3  to{world.x - pose.position.x, world.y - pose.position.y,
                   world.z - pose.position.z};
    const float depth = dot(to, axes.forward);
    if (depth < kMinDepth) return false;

    const float reach  = depth * std::tan(pose.fov * 0.5f);
    const float aspect = s_aspect.load(std::memory_order_relaxed);
    float       x = dot(to, axes.right) / reach;
    float       y = dot(to, axes.up) / reach;
    if (pose.fov_axis == 1) y *= aspect;
    else                    x /= aspect;
    out = {(x + 1.0f) * 0.5f, (1.0f - y) * 0.5f};
    return true;
}
