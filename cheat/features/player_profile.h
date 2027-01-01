#pragma once
#include <cstdint>
#include <string>

// Opens the game's own profile screen of a player.
namespace features::player_profile {

enum class State { Ready, Unavailable, NotInMenus, FarmRunning, Opening };

void init(uintptr_t base);

State state();

// `user` is encounters::Player::user. Opens over the screen in front.
void request(const std::string& user);

// Opens a profile that was asked for. Call on the game thread, before a frame.
void tick();

} // namespace features::player_profile
