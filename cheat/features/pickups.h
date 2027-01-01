#pragma once
#include "../utils/math.h"
#include <cstdint>
#include <vector>

namespace features::pickups {

// The auto-pilot drives through the items an event hides on its tracks, such as pizzas.
extern bool enabled;

void install_hook(uintptr_t base);

// Call once per race step with the player's car, or 0 when there is none. Game thread only.
void tick(uintptr_t car, bool new_race);

// Replaces the AI's steering while an item is within reach of the player's car.
bool steer(uintptr_t driver, uintptr_t car, float& value);

// The car still has to move over to the item ahead, a bad moment for more speed.
bool lining_up();

void set_wrecked(bool wrecked);

// Reported by the finish requests.
void race_over();

// Turned on, with the auto-pilot or the farm driving.
bool active();

// The items next to a road, and how many of such a list can still be picked up.
std::vector<uintptr_t> along(const std::vector<Vec3>& points);
int32_t left(const std::vector<uintptr_t>& collectibles);

// False when the items or the AI's steering could not be hooked on this build.
bool available();

} // namespace features::pickups
