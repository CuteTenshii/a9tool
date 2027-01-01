#pragma once
#include <cstdint>

namespace features::car_assembly {

// Assembles the ready parts of cars built from parts, one after another.
extern bool enabled;

void init(uintptr_t base);

// Takes the main menu's data provider. Game thread only.
void claim_ready(void* provider);

// False when the request cannot be sent on this build.
bool available();

} // namespace features::car_assembly
