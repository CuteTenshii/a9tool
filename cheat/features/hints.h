#pragma once
#include <cstdint>

namespace features::hints {

// Starts a race without the screen that explains its mode.
extern bool skip_enabled;

void install_hook(uintptr_t base);

// False when the explanations could not be hooked on this build.
bool available();

} // namespace features::hints
