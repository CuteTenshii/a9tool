#pragma once
#include <cstdint>

namespace features::speedhack {

// Whole-simulation speedup: repeats the race step so the physics, AI and the
// timer all run faster. This is what drifts the multiplayer clock.
extern bool  enabled;
extern float multiplier;

// Raises the top speed and the acceleration of the player's car alone, so the race
// timer stays at 1x.
extern bool  velocity_enabled;
extern float velocity_multiplier;

constexpr float MIN_MULTIPLIER = 1.0f;
constexpr float MAX_MULTIPLIER = 10.0f;

void install_hook(uintptr_t base);

// Call once per race frame with the player's car and its physics, or 0 for neither.
void set_local_car(uintptr_t car, uintptr_t physics);

} // namespace features::speedhack
