#pragma once
#include <cstdint>
#include <vector>

// The cars of the player's garage. Game thread only.
namespace game::garage {

// How the game returns a number that may be missing.
struct OptionalInt {
    int32_t value;
    bool    present;
};

// Every car, owned or not. Takes the main menu's data provider. False when the garage is not
// laid out as expected.
bool read_cars(void* provider, std::vector<void*>& cars);

// The real state, whatever car_spoof shows the game.
bool    is_owned(void* car);
int32_t car_id(void* car);

// The car's blueprints and upgrades, null when it has none.
void* car_stats(void* car);

int32_t blueprints(void* stats);

} // namespace game::garage
