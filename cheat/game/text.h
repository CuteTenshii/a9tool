#pragma once
#include <cstdint>
#include <string>

// The game's own translated texts.
namespace game::text {

void install_hook(uintptr_t base);

// Brand and model of a car of the garage, in the game's language. "Car 94" when the game's
// texts could not be read. Game thread only.
std::string car_name(void* car);

} // namespace game::text
