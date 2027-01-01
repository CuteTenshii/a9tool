#pragma once
#include <cstdint>

namespace features::rivals {

// The AI cars of career races and daily events steer badly and never use nitro.
extern bool    dumb_enabled;
extern int32_t dumbness;   // percent

constexpr int32_t MIN_DUMBNESS = 10;
constexpr int32_t MAX_DUMBNESS = 100;

// False when the AI could not be hooked on this build.
bool available();

// Never true for the player's car, nor before it is known. Safe from any thread.
bool is_dumb(uintptr_t car);

// Spoils a steering decision of a car that is_dumb().
void steer(uintptr_t car, float& value);

// Reported by the requests that start a solo race.
void race_starting();

// Call once per race step with the player's car, or 0 when there is none. Game thread only.
void tick(uintptr_t player_car, int64_t delta_us);

} // namespace features::rivals
