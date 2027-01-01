#pragma once
#include <cstdint>

namespace features::garage {

extern bool    enabled;
extern int32_t level;

// 60 is the highest level the game offers.
constexpr int32_t MIN_LEVEL = 1;
constexpr int32_t MAX_LEVEL = 60;

void clamp_level();
void install_hook(uintptr_t base);

// False when the getter could not be hooked on this build.
bool available();

// Level the game last returned before spoofing, or -1 if it has not asked yet.
int32_t real_level();

} // namespace features::garage
