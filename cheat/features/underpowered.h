#pragma once
#include <cstdint>

namespace features::underpowered {

// Starts a career race without the "underpowered car" warning.
extern bool ignore_enabled;

void install_hook(uintptr_t base);

// False when the warning could not be hooked on this build.
bool available();

} // namespace features::underpowered
