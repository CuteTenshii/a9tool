#pragma once
#include <cstdint>

namespace features::countdown {

// Starts career races and daily events without the 3-2-1.
extern bool skip_enabled;

void install_hook(uintptr_t base);

// False when the race could not be hooked on this build.
bool available();

} // namespace features::countdown
