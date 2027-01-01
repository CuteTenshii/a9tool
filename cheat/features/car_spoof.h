#pragma once
#include <cstdint>

namespace features::car_spoof {

// Shows every car as owned. The server keeps the real list, and so does
// game::garage::is_owned, which the features that send requests use.
extern bool enabled;

void install(uintptr_t base);

// Puts the game's own check back. Call before waiting for the hook bodies to finish.
void remove();

// False when the car was not recognised on this build.
bool available();

} // namespace features::car_spoof
