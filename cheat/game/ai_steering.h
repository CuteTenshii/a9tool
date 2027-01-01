#pragma once
#include <cstdint>

// How the game's AI drivers steer, the one that drives the player's car included.
namespace game::ai_steering {

// The game's own layout.
struct Steering {
    bool  drift;
    float value;   // -1 to 1
};

// Runs for every decision of every driver and may change it.
using Adjust_t = void(*)(uintptr_t driver, uintptr_t car, Steering& steering);

void install_hook(uintptr_t base, Adjust_t adjust);

// False when the steering could not be hooked on this build.
bool available();

} // namespace game::ai_steering
