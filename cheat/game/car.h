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

// The car an AI driver steers, or 0 when it cannot be read.
uintptr_t from_driver(uintptr_t driver);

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

struct NitroLevels {
    uint32_t raw_state;      // first four bytes of the state, for the log
    int32_t  active;         // level burning now, -1 for none
    bool     allowed;
    bool     available[3];
};
NitroLevels nitro_levels(uintptr_t car);

bool is_jumping(uintptr_t car);
bool is_wrecked(uintptr_t car);

// Raw motion flags, one byte each, for the log.
uint64_t motion_flags(uintptr_t car);

// The object the drivers of a drive controller hang off, or 0.
uintptr_t drivers(uintptr_t controller);

// Asks for a 360 the way the AI does. False when the car's input is not the known class.
bool spin(uintptr_t controller);

// The physics object the wreck function is called with, or 0 when the car is not
// of the class these field offsets were derived from.
uintptr_t physics(uintptr_t car);

} // namespace game::car
