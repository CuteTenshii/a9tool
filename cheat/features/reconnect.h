#pragma once
#include <cstdint>

namespace features::reconnect {

// Restarts the game's session from the splash screen, where it connects to its server again.
void init(uintptr_t base);

// False when the game's function was not found on this build.
bool available();

// True while it can be done, which is only in the menus.
bool ready();
void request();

// Runs a reconnect that was asked for. Call on the game thread, before a frame.
void tick();

} // namespace features::reconnect
