#pragma once
#include <cstdint>

namespace features::analytics {

// Keeps the game from telling its server which screens you open and what you do there.
extern bool block_enabled;

void install_hook(uintptr_t base);

// False when the request could not be hooked on this build.
bool available();

} // namespace features::analytics
