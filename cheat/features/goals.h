#pragma once
#include "../game/requests.h"
#include <cstdint>

namespace features::goals {

// Counts every condition of a race's goals as completed.
extern bool enabled;

void install_hook(uintptr_t base);

// Kept to look up a finished career race's goals. Takes the main menu's game modes object, or
// null once it is gone. Game thread only.
void set_game_modes(void* game_modes);

// Reported by the start requests. Game thread only.
void career_starting(int32_t event_id);
void daily_event_starting(int32_t car_id);
void special_event_starting(int32_t event_id, int32_t stage_id, int32_t car_id);

// Changes the stats to what the goals ask for while turned on. Call it after everything that
// needs the real ones.
void race_finishing(const game::requests::Finish& finish);

} // namespace features::goals
