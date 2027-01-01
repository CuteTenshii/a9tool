#pragma once
#include <cstdint>

namespace features::ads_block {

// Keeps the free claims open on an account once linked to a platform that has ads.
extern bool ignore_enabled;

void install_hook(uintptr_t base);

// False when the check could not be hooked on this build.
bool available();

} // namespace features::ads_block
