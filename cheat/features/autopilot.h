#pragma once
#include <cstdint>

namespace features::autopilot {

// Lets the game's own AI driver steer the local car.
extern bool enabled;

void init(uintptr_t base);

// Takes the local racer's player object. Game thread only.
void tick(uintptr_t player);

// Waits for the game thread to hand the car back. Call while the hooks are live.
void release();

} // namespace features::autopilot
