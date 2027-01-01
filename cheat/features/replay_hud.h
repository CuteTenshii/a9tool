#pragma once
#include "../game/camera_pose.h"

namespace features::replay_hud {

// Shows the game's own race HUD during replays, which the game hides.
extern bool enabled;
// A nitro bar below every car but the player's.
extern bool nitro_bars_enabled;

// Call with every pose of the race camera. Game thread only.
void update(const game::CameraPose& pose);
void render();

} // namespace features::replay_hud
