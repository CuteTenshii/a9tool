#pragma once
#include <cstdint>
#include <string>

namespace features::auto_upgrade {

// Buys upgrade stages with credits for the owned cars that match the filters, cheapest first.
extern bool enabled;

constexpr int CLASS_COUNT = 5;   // in the game's order: A, B, C, D, S
constexpr int STAT_COUNT  = 4;   // top speed, acceleration, handling, nitro
constexpr int PART_RARITY_COUNT = 3;   // uncommon, rare, epic
constexpr int32_t MIN_STARS = 1;
constexpr int32_t MAX_STARS = 6;

extern bool    classes[CLASS_COUNT];
extern bool    stats[STAT_COUNT];
extern int32_t min_stars;
extern int32_t max_stars;
extern int32_t min_rank;
extern int32_t max_rank;       // 0: no limit. Checked before each stage, which can pass it
extern int32_t max_stage;      // 0: as far as the stars allow
extern int32_t keep_credits;
extern bool    include_lent;   // cars an event lends ("FREE TRY"), once seen on a screen
// Import parts, highest rank first, once no stage is affordable. Owned cars only, no wildcards.
extern bool    apply_parts;
extern bool    part_rarities[PART_RARITY_COUNT];

void clamp_filters();
void init(uintptr_t base);

// Takes the main menu's data provider. Game thread only.
void claim_ready(void* provider);

// Remembers the lent cars of a car list or a car's page. Takes any screen. Game thread only.
void note_lent_cars(void* screen);

// Goes on after a refused upgrade.
void resume();

// Why the last check bought nothing.
enum class Idle { None, NoCars, NothingToBuy, CreditLimit, NoBalance };

struct Status {
    int32_t bought;    // stages, since the tool was loaded
    int32_t parts;     // import parts applied
    int64_t spent;
    bool    stopped;   // by a refused upgrade
    Idle    idle;
    int32_t price;     // of the stage or part the credit limit holds back
    int32_t balance;   // the real one
};
Status status();

// False when the request cannot be sent on this build.
bool available();
bool parts_available();

// "3 stages and 1 import part for 24000 credits". Leaves out what is zero.
std::string describe(int32_t stages, int32_t parts, int64_t spent);

} // namespace features::auto_upgrade
