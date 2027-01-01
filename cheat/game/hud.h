#pragma once
#include "../utils/math.h"
#include <cstdint>

// The race HUD of the game, updated once per frame on the game's own thread.
namespace game::hud {

// Run on the game's own thread.
struct Callbacks {
    void (*before_update)(uintptr_t hud);
    void (*after_update)(uintptr_t hud);
    // Whether the HUD stays on while another screen covers the race's. Any thread.
    bool (*keep_shown)();
};

void install_hooks(uintptr_t base, const Callbacks& callbacks);

// False when the HUD could not be hooked on this build.
bool available();

// Shows or hides the HUD of the race that was driven last. False when that one is gone.
// Game thread only.
bool set_visible(bool visible);

// One of an object's interfaces; their offsets are in its virtual base table.
void* interface_of(uintptr_t object, uintptr_t entry);

// The camera the HUD places the names above cars with. Only valid during the HUD update.
void* camera(uintptr_t hud);

// Where a world position is on screen: 0..1 from the top left corner, beyond that when it is
// outside. False when it is behind the camera.
bool project(void* camera, const Vec3& world, Vec2& out);

} // namespace game::hud
