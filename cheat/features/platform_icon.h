#pragma once
#include <cstdint>

namespace features::platform_icon {

// Shows which platform the other players are on instead of just mobile, PC or console.
extern bool real_enabled;

void install_hook(uintptr_t base);

// False when the icons could not be hooked on this build.
bool available();

} // namespace features::platform_icon
