#include "speedhack.h"

bool  features::speedhack::enabled    = false;
float features::speedhack::multiplier = 2.0f;
bool  features::nitro::enabled        = false;
bool  features::invuln::enabled       = false;
bool  features::tokens::enabled       = false;
int32_t features::tokens::fixed_value = 999999;

// Logic moved to game::hk_car_state — applied directly to the snapshot each tick.
void features::speedhack::apply() {}
