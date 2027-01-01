#pragma once
#include <cstdint>

namespace features::screen_log {

// Logs the name of each screen the game opens.
void install_hook(uintptr_t base);

} // namespace features::screen_log
