#include "hud.h"
#include "../features/car_names.h"
#include "../features/esp.h"
#include "../features/replay.h"
#include "../features/replay_hud.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <atomic>

namespace {

using UpdateHud_t    = void(*)(uintptr_t hud);
using UpdateScreen_t = void*(*)(uintptr_t screen, void* time, void* delta);
using IsShown_t      = bool(*)(uintptr_t handle);

struct Projection {
    Vec3 position; // x and y from -1 to 1, y pointing up
    bool valid;
};
static_assert(offsetof(Projection, valid) == offsets::HUD_PROJECTION_VALID);

UpdateHud_t    o_update_hud    = nullptr;
UpdateScreen_t o_update_screen = nullptr;
IsShown_t      o_is_shown      = nullptr;
bool        s_hooked     = false;
uintptr_t   s_base       = 0;
uintptr_t   s_hud        = 0; // game thread only

uintptr_t              s_updating_screen = 0; // game thread only
std::atomic<uintptr_t> s_hud_handle{0};       // of the screen the HUD is on, only compared

// The HUD's memory may have been freed or used for something else since its last update.
bool hud_alive() {
    uintptr_t tick = 0, object = 0;
    return s_hud && mem::safe_read(s_hud + offsets::HUD_TICK, &tick, sizeof(tick)) &&
           tick == s_base + offsets::HUD_TICK_RVA &&
           mem::safe_read(s_hud + offsets::HUD_TICK_OBJECT, &object, sizeof(object)) &&
           object == s_hud;
}

void hk_update_hud(uintptr_t hud) {
    hookguard::Scope guard;
    s_hud = hud;
    if (s_updating_screen)
        s_hud_handle = mem::read<uintptr_t>(s_updating_screen + offsets::SCREEN_HANDLE);
    features::car_names::before_hud_update(hud);
    o_update_hud(hud);
    features::car_names::after_hud_update(hud);
    features::esp::update(game::hud::camera(hud));
}

void* hk_update_screen(uintptr_t screen, void* time, void* delta) {
    hookguard::Scope guard;
    // Popups run a nested loop from inside an update, so this can be entered again.
    const uintptr_t outer = s_updating_screen;
    s_updating_screen = screen;
    void* const result = o_update_screen(screen, time, delta);
    s_updating_screen = outer;
    return result;
}

bool hk_is_shown(uintptr_t handle) {
    hookguard::Scope guard;
    // The replay screen covers the race's, and the UI of a covered one is not updated or drawn.
    return o_is_shown(handle) || (handle == s_hud_handle && features::replay_hud::enabled &&
                                  features::replay::playing());
}

} // namespace

void game::hud::install_hook(uintptr_t base) {
    s_base   = base;
    s_hooked = hook::create("update_hud", base, offsets::UPDATE_TAGS_RVA, hk_update_hud,
                            &o_update_hud);
    hook::create("update_screen", base, offsets::SCREEN_UPDATE_RVA, hk_update_screen,
                 &o_update_screen);
    hook::create("screen_shown", base, offsets::SCREEN_SHOWN_RVA, hk_is_shown, &o_is_shown);
}

bool game::hud::available() { return s_hooked; }

bool game::hud::set_visible(bool visible) {
    if (!hud_alive()) return false;
    void* const view = interface_of(s_hud, offsets::HUD_VIEW_ENTRY);
    if (mem::vcall<bool>(view, offsets::TAG_VIEW_VT_VISIBLE) != visible)
        mem::vcall<void>(view, offsets::TAG_VIEW_VT_SET_VISIBLE, visible);
    return true;
}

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
