#pragma once
#include <cstdint>

namespace features::respawn {

// Puts the player's car back on the road as soon as it is wrecked.
extern bool instant_enabled;

void init(uintptr_t base);

// Once per race step with the player's racer and its car. Game thread only.
void tick(uintptr_t racer, uintptr_t car);

} // namespace features::respawn
