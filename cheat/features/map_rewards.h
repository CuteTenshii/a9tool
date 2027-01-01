#pragma once
#include <cstdint>

namespace features::map_rewards {

// Claims the unlocked rewards on the career map, such as "10 Tokens".
extern bool enabled;

void init(uintptr_t base);

// Shows rewards claimed off the map as claimed on it. Takes any screen that was just shown.
// Game thread only.
void screen_shown(void* screen);

// Notes which rewards are ready. Takes the main menu's game modes object, which may not
// outlive the menu. Game thread only.
void collect(void* game_modes);

// Claims the next one noted. Takes the main menu's data provider. Game thread only.
void claim_ready(void* provider);

// False when the claim cannot be sent on this build.
bool available();

} // namespace features::map_rewards
