#pragma once
#include "../offsets.h"
#include "../utils/math.h"
#include <cstddef>
#include <cstdint>

namespace game {

// What the game hands to a view every frame. Unrotated, the camera looks along +Y with Z up.
struct CameraPose {
    Vec3    position;
    float   rotation[4]; // quaternion x, y, z, w
    int32_t fov_axis;    // 1 when the FOV is the horizontal one, else it is the vertical one
    float   fov;         // radians
};
static_assert(sizeof(CameraPose) == offsets::CAMERA_POSE_SIZE);
static_assert(offsetof(CameraPose, fov) == offsets::CAMERA_POSE_FOV);

// Width over height of the screen; the render thread reports it on every frame.
void set_screen_aspect(float aspect);

// Where a world position is on screen: 0..1 from the top left corner, beyond that when it is
// outside. False when it is behind the camera or less than a metre in front of it.
bool project(const CameraPose& pose, const Vec3& world, Vec2& out);

} // namespace game
