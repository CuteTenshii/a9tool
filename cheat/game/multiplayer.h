#pragma once
#include <cstdint>

namespace game::multiplayer {

void init(uintptr_t base);

// The panel of the current series, which has the GET READY button. Null when the hub shows none.
// Game thread only.
void* series_panel(const void* hub);

// True when the car needs a higher division than your real one. The list is the car list of the
// Multiplayer Series. Game thread only.
bool car_locked(const void* car_list, void* car);

} // namespace game::multiplayer
