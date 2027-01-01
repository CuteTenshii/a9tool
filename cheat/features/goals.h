#pragma once
#include <cstdint>

namespace features::goals {

// Counts every condition of a race's goals as completed.
extern bool enabled;

void install_hook(uintptr_t base);

// Kept to look up a finished career race's goals. Takes the main menu's game modes object, or
// null once it is gone. Game thread only.
void set_game_modes(void* game_modes);

// False when the career result could not be hooked on this build.
bool available();
// The same for the races of special events.
bool special_events_available();

} // namespace features::goals
