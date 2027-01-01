#pragma once
#include <string>

// The other players of a race, as the HUD and the results know them.
namespace game::player {

// Takes the name interface of a player. Empty when it has no name. Game thread only.
std::string name(void* player_info);

} // namespace game::player
