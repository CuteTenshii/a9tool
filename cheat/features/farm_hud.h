#pragma once
#include "farm.h"

namespace features::farm_hud {

// Shows the farm's progress in a small window, also while the menu is closed.
extern bool enabled;

// What the farm is doing, or what it needs from you to begin.
const char* step(const farm::Status& status);
void render();

} // namespace features::farm_hud
