#pragma once
#include "../utils/math.h"
#include <cstdint>
#include <vector>

namespace features::route {

// The auto-pilot takes the road that should be fastest at every fork, turns and wrecks included.
extern bool fastest_enabled;

void install_hook(uintptr_t base);

// Call once per race step with the player's car, or 0 when there is none. Game thread only.
void tick(uintptr_t car, bool new_race);

// The road from the car on, along the way the AI has planned. Empty when it is not known.
// Only from the AI's steering of the player's car.
std::vector<Vec3> ahead(uintptr_t driver, const Vec3& position, float meters);

// The player's car was wrecked; the road it was on gets a worse estimate from now on.
void wrecked();

// False when the AI's choice of roads could not be hooked on this build.
bool available();

} // namespace features::route
