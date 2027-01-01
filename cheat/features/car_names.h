#pragma once
#include <cstdint>

namespace features::car_names {

// Shows the names above all cars, not just above those close ahead.
extern bool always_enabled;
// Adds the distance to the player's car below each name.
extern bool distance_enabled;

void install_hook(uintptr_t base);
void before_hud_update(uintptr_t hud);
void after_hud_update(uintptr_t hud);

// False when the names could not be hooked on this build.
bool available();
// False when their text cannot be changed on this build.
bool distance_available();

} // namespace features::car_names
