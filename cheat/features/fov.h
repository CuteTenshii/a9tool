#pragma once
#include <cstdint>

namespace features::fov {

// Widens or narrows the race camera; the garage and menus keep theirs.
extern bool    enabled;
extern int32_t percent;

constexpr int32_t MIN_PERCENT = 60;
constexpr int32_t MAX_PERCENT = 180;

void install_hook(uintptr_t base);

// False when the camera could not be hooked on this build.
bool available();

} // namespace features::fov
