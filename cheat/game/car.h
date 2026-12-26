#pragma once
#include "../utils/math.h"
#include <cstdint>

// Reads and drives a car through the same virtual interface the game's own HUD
// and script bindings use, so no protected value is ever touched in place.
// Everything here calls game code: use it on the game thread only.
namespace game::car {

void init(uintptr_t base);

// The racer's car, or 0 when the slot does not hold a usable one.
uintptr_t from_racer(uintptr_t racer);

Vec3 position(uintptr_t car);
Vec3 velocity(uintptr_t car);
Vec3 angular_velocity(uintptr_t car);

struct Nitro {
    float points;
    float max;
    bool  firing;
};
Nitro nitro(uintptr_t car);
void  add_nitro(uintptr_t car, float points);

// The physics object the wreck function is called with, or 0 when the car is not
// of the class these field offsets were derived from.
uintptr_t physics(uintptr_t car);

} // namespace game::car
