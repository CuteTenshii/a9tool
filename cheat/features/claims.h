#pragma once
#include <cstdint>

namespace features::claims {

// Claims finished daily goals and challenges whenever the main menu refreshes.
extern bool enabled;

void install_hook(uintptr_t base);

// Claims everything that is ready, packs, season and map rewards included. Game thread only.
void claim_ready();

// Claims event rewards from an event's own pages too. Takes any screen that was just shown.
// Game thread only.
void screen_shown(void* screen);

// Call once the hooks are off: a claim still in flight then starts no other.
void stop();

// False when the menu could not be hooked on this build.
bool available();

} // namespace features::claims
