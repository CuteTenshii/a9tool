#pragma once
#include <cstdint>

namespace features::device_id {

void init(uintptr_t base);

// Deletes the saved device ID. The game makes a new one at its next start and uses the old
// one until then. Any thread: the game's store has its own lock.
bool reset();

// False when the store cannot be used on this build.
bool available();

} // namespace features::device_id
