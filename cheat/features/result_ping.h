#pragma once
#include <cstdint>

namespace features::result_ping {

// Shows each player's ping next to the name in the results of a multiplayer race.
extern bool enabled;

void install_hook(uintptr_t base);

// False when the results could not be hooked on this build.
bool available();

} // namespace features::result_ping
