#pragma once
#include <cstdint>

// The requests the game sends to its server.
namespace game::requests {

// Logs the name of every request, whether the game or this tool sent it.
void install_hook(uintptr_t base);

} // namespace game::requests
