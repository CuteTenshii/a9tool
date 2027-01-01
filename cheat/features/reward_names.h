#pragma once
#include "../game/career.h"
#include <string>

namespace features::reward_names {

// What a reward is, such as "12 Blueprints for Porsche 911 GT3 RS". Takes the main menu's data
// provider. Empty for a type without a name. Game thread only.
std::string describe(void* provider, const game::career::Reward& reward);

} // namespace features::reward_names
