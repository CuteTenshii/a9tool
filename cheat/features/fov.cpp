#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>
#include <cstddef>

bool    features::fov::enabled = false;
int32_t features::fov::percent = 130;

namespace {

struct CameraPose {
    float   position[3];
    float   rotation[4];
    int32_t fov_axis;
    float   fov;  // radians
};
static_assert(sizeof(CameraPose) == offsets::CAMERA_POSE_SIZE);
static_assert(offsetof(CameraPose, fov) == offsets::CAMERA_POSE_FOV);

// The projection flips inside out at 180 degrees; stop well short of it.
constexpr float kMaxFov = 2.44f;

using SetPose_t = void(*)(void* view, const CameraPose* pose);

SetPose_t o_set_pose  = nullptr;
uintptr_t s_race_view = 0;
bool      s_hooked    = false;

void hk_set_pose(void* view, const CameraPose* pose) {
    hookguard::Scope guard;
    using namespace features::fov;
    // The garage and the menus use the same code with their own view classes.
    if (!enabled || *static_cast<const uintptr_t*>(view) != s_race_view)
        return o_set_pose(view, pose);

    CameraPose scaled = *pose;
    const int32_t scale = std::clamp(percent, MIN_PERCENT, MAX_PERCENT);
    // Never below the game's own value when that is already past the limit.
    const float limit = std::max(kMaxFov, pose->fov);
    scaled.fov = std::min(pose->fov * static_cast<float>(scale) / 100.0f, limit);

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[fov] first race pose: %.3f rad (axis %d), passed on as %.3f rad\n",
                      pose->fov, pose->fov_axis, scaled.fov);
    }
    o_set_pose(view, &scaled);
}

} // namespace

void features::fov::install_hook(uintptr_t base) {
    s_race_view = base + offsets::RACE_VIEW_VTABLE_RVA;
    s_hooked = hook::create("set_camera_pose", base, offsets::SET_CAMERA_POSE_RVA,
                            hk_set_pose, &o_set_pose);
}

bool features::fov::available() { return s_hooked; }
