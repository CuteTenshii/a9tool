#pragma once
#include <cstdint>

namespace features::drive_log {

// Writes the player's speed, nitro use and race time to the log.
extern bool enabled;

void init(uintptr_t base);

// Call once per race step of delta_us microseconds. Game thread only.
void tick(uintptr_t controller, uintptr_t car, int64_t delta_us, bool new_race);

// Takes the RaceStats the game is about to report.
void race_finished(const uint8_t* stats);

} // namespace features::drive_log
