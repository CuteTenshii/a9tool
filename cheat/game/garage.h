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

// Index into A, B, C, D, S, the game's own order.
uint8_t car_class(void* car);

int32_t stars(void* stats);
int32_t rank(void* stats);

struct Upgrade {
    uint8_t stage;      // the current one
    int32_t price;      // of the next stage
    int32_t currency;   // offsets::CURRENCY_*
};

enum class UpgradeState { Unreadable, Unavailable, Ready };

// Unavailable when the stat is maxed, needs more stars or has no price; only the stage is set then.
UpgradeState next_upgrade(void* car, uint8_t stat, Upgrade& out);

} // namespace game::garage
