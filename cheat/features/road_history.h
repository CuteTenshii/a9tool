#pragma once
#include <cstdint>

// How often the player's car was wrecked on each road, kept between sessions.
namespace features::road_history {

// Counts a road once per race, however many laps there are.
struct Entry {
    uint64_t road;   // a key made from its shape: the game's ids repeat on every track
    int32_t  drives;
    int32_t  wrecks;
};

void load();
void save();

// Adds the road when it is new. The reference is good until the next call.
Entry& of(uint64_t road);

} // namespace features::road_history
