#pragma once
#include <cstdint>

// The game's menus: everything that is neither a race nor the loading screen before one.
namespace game::menus {

void init(uintptr_t base);

// Looks again whether the menus are up. Returns the object that runs them, or null unless they
// are up and can be left. Game thread only.
void* refresh();

// As of the last refresh(). Any thread.
bool open();

// The tool is about to leave them, which the game only shows later.
void mark_closed();

} // namespace game::menus
