#pragma once
#include <cstdint>

namespace features::reward_screens {

// Skips the screens that only list rewards already granted, and "TRIUMPH REWARD UNLOCKED".
// Card pack openings have their own screen and still play.
extern bool skip_enabled;

void install_hook(uintptr_t base);

// False when the screens could not be hooked on this build.
bool available();

} // namespace features::reward_screens
