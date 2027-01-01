#pragma once
#include <cstdint>

namespace features::rank_spoof {

// Shows another league and division as the current multiplayer rank. The event keeps the
// real one, and so does the server.
extern bool    enabled;
extern int32_t league;    // 0 is Bronze
extern int32_t division;  // 1 is division I, the highest

constexpr int32_t LEAGUE_COUNT = 6;
constexpr int32_t MIN_DIVISION = 1;
constexpr int32_t MAX_DIVISION = 5;

struct Rank {
    int32_t league   = -1;  // -1 until the game has asked for the rank
    int32_t division = 0;
};

void clamp_rank();
void install(uintptr_t base);

// Puts the game's own getters back. Call before waiting for the hook bodies to finish.
void remove();

// False when the series event was not recognised on this build.
bool available();

Rank real();

} // namespace features::rank_spoof
