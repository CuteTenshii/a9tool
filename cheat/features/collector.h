#pragma once
#include <cstdint>

namespace features::collector {

// Claims the "Collector Rewards" special events give for completed conditions.
extern bool enabled;

void init(uintptr_t base);

// Takes the main menu's data provider and game modes object. Game thread only.
void claim_ready(void* provider, void* game_modes);

// False when the claim cannot be sent on this build.
bool available();

} // namespace features::collector
