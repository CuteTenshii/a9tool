#pragma once
#include "solo_rewards.h"
#include <cstdint>
#include <vector>

// The hub screen of one stage of a Showroom event, "Vault" in the game's names.
namespace game::special_event {

using solo_rewards::Progress;
using solo_rewards::Tickets;

struct Stage {
    int32_t id;
    int32_t conditions_met;
    int32_t conditions;
    bool    completed;
};

void init(uintptr_t base);

bool is_hub(const void* screen);

// False when it could not be read.
bool stage(const void* hub, Stage& out);

// NEXT claims the result of an autoplay instead of leading to a race.
bool next_claims_autoplay(const void* hub);

// The goals behind the reward cards. Empty when they could not be read.
std::vector<void*> goals(const void* hub);
Progress progress(void* goal);

// The goal's vector of conditions, laid out like the ones of career goals. Null when it has none.
const void* conditions(void* goal);

// False when they could not be read.
bool tickets(const void* hub, Tickets& out);

} // namespace game::special_event
