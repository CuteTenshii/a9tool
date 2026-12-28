#pragma once
#include "../utils/math.h"
#include <cstdint>

// The things a race lets cars pick up. Tracks have placeholders among them, which an event can
// swap for an item of its own, such as gingerbread men or pizzas.
// Everything here takes the collectible's complete object and needs it to be alive.
namespace game::collectible {

void init(uintptr_t base);

struct Placeholder {
    uint8_t type;
    uint8_t item;   // the type this race swapped it for, or the same one
};

// False for ordinary pickups, and for objects that are not of the known class.
// Call it once the collectible is complete.
bool placeholder(uintptr_t collectible, Placeholder& out);

Vec3 position(uintptr_t collectible);
bool can_be_picked_up(uintptr_t collectible);
bool picked_up(uintptr_t collectible);

} // namespace game::collectible
