#pragma once
#include <cstdint>

namespace features::evidence {

// Keeps every race-end request's "evidences" list empty, from the detector's only writer
// to the serialiser all of them share. No toggle: a mid-race flip would send half a race.
void install_hook(uintptr_t base);

} // namespace features::evidence
