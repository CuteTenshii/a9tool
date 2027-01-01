#pragma once
#include <cstdint>

namespace features::speedrun {

// Uses shockwaves and 360s while the auto-pilot drives. The AI hoards its nitro.
extern bool enabled;

void install_hook(uintptr_t base);

// Call once per race step with the player's car, or 0 when there is none. Game thread only.
void tick(uintptr_t controller, uintptr_t car, int64_t delta_us, bool new_race);

// Call with every steering decision of an AI driver, before filter_drift().
void look_ahead(uintptr_t driver, uintptr_t car);

// In m/s, for the corners ahead of the player's car. 0 when there is no limit or it is not known.
float safe_speed();

// Whether the AI may drift now. Changes nothing for other cars or while turned off.
bool filter_drift(uintptr_t driver, uintptr_t car, bool wanted);

// False when the AI's nitro choice could not be hooked on this build.
bool available();

} // namespace features::speedrun
