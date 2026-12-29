#include "hud.h"
#include "../features/esp.h"
#include "../features/features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"

namespace {

using UpdateHud_t = void(*)(uintptr_t hud);

struct Projection {
    Vec3 position; // x and y from -1 to 1, y pointing up
    bool valid;
};
static_assert(offsetof(Projection, valid) == offsets::HUD_PROJECTION_VALID);

UpdateHud_t o_update_hud = nullptr;
bool        s_hooked     = false;

void hk_update_hud(uintptr_t hud) {
    hookguard::Scope guard;
    features::car_names::before_hud_update(hud);
    o_update_hud(hud);
    features::car_names::after_hud_update(hud);
    features::esp::update(game::hud::camera(hud));
}

} // namespace

void game::hud::install_hook(uintptr_t base) {
    s_hooked = hook::create("update_hud", base, offsets::UPDATE_TAGS_RVA, hk_update_hud,
                            &o_update_hud);
}

bool game::hud::available() { return s_hooked; }

void* game::hud::interface_of(uintptr_t object, uintptr_t entry) {
    const uintptr_t bases = object + offsets::HUD_OBJECT_BASES;
    return reinterpret_cast<void*>(bases + mem::read<int32_t>(mem::read<uintptr_t>(bases) + entry));
}

void* game::hud::camera(uintptr_t hud) {
    void* const view = interface_of(mem::read<uintptr_t>(hud + offsets::HUD_LOCAL_PLAYER),
                                    offsets::LOCAL_VIEW_ENTRY);
    void* out = nullptr;
    mem::vcall<void*>(view, offsets::LOCAL_VIEW_VT_CAMERA, &out);
    return out;
}

bool game::hud::project(void* camera, const Vec3& world, Vec2& out) {
    const Vec3 eye = *mem::vcall<const Vec3*>(camera, offsets::HUD_CAMERA_VT_POSITION);
    Vec3       forward{};
    mem::vcall<void*>(camera, offsets::HUD_CAMERA_VT_FORWARD, &forward);
    const float depth = (world.x - eye.x) * forward.x + (world.y - eye.y) * forward.y +
                        (world.z - eye.z) * forward.z;
    if (depth <= 0.0f) return false;

    Projection projection{};
    mem::vcall<void*>(camera, offsets::HUD_CAMERA_VT_PROJECT, &projection, &world);
    if (!projection.valid) return false;
    out = {(projection.position.x + 1.0f) * 0.5f, (1.0f - projection.position.y) * 0.5f};
    return true;
}
