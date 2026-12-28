#pragma once
#include <cstdint>
#include <string>

// The game's own translated texts.
namespace game::text {

void install_hook(uintptr_t base);

// Brand and model of a car of the garage, in the game's language. "Car 94" when the game's
// texts could not be read. Game thread only.
std::string car_name(void* car);

// False when labels cannot be written on this build.
bool can_set_labels(uintptr_t base);

// Shows any text on a label of the game's UI. Game thread only.
void set_label(void* label, const std::string& text);

} // namespace game::text
