#pragma once
#include <cstdint>

namespace features::invuln {

extern bool enabled;

// Which car's wrecks to refuse; 0 refuses none.
void set_local_physics(uintptr_t physics);
void install_hook(uintptr_t base);

} // namespace features::invuln
