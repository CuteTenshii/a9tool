#pragma once
#include <cstdint>
#include <optional>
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

// Whether the next part of a car built from parts can be assembled.
bool is_part_ready(void* car);

struct AssemblyProgress {
    int32_t blueprints;
    int32_t assembled;  // how many of them the assembled parts took
};

// Empty when the player has no data on the car.
std::optional<AssemblyProgress> assembly_progress(void* car);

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
// The game refuses every car you do not own, so a lent one needs its stage limit.
UpgradeState next_upgrade(void* car, uint8_t stat, Upgrade& out,
                          std::optional<uint8_t> lent_stage_limit = std::nullopt);

constexpr uint8_t PART_RARITY_COUNT = 3;   // uncommon, rare, epic

struct Part {
    uint8_t rarity;
    uint8_t tier;      // of the slot it goes into
    int32_t id;
    int32_t applied;   // parts of this rarity the stat has already
    int32_t price;
    int32_t currency;  // offsets::CURRENCY_*
};

enum class PartState { Unreadable, NoSlot, NoPart, Ready };

// The import part the APPLY button would use next. Leaves wildcard parts out.
PartState next_part(void* car, uint8_t stat, uint8_t rarity, Part& out);

// A car an event lends ("FREE TRY") that the game lets you upgrade.
struct LentCar {
    int32_t id;
    uint8_t stage_limit;
};

// Takes any screen; empty unless it is a car list or a car's page. A list fills up after it is
// first shown.
std::vector<LentCar> read_lent_cars(void* screen);

} // namespace game::garage
