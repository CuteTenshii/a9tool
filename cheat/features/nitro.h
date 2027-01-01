#pragma once
#include <cstdint>

namespace features::nitro {

extern bool enabled;

// Tops up the local car. Game thread only.
void tick(uintptr_t car);

} // namespace features::nitro
