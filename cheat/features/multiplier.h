#pragma once
#include <cstdint>

namespace features::multiplier {

// Claims the "multiply your credits" offer shown after a race.
extern bool enabled;

void install_hook(uintptr_t base);

// A claim was sent and the server has not answered yet.
bool claiming();

// False when the offer could not be hooked on this build.
bool available();

} // namespace features::multiplier
