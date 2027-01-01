#pragma once
#include <cstdint>

namespace features::car_news {

// Leaves the cars that car_unlock, car_assembly and star_up handle out of the "You have enough
// blueprints" and "Part ready to build" popup.
void install_hook(uintptr_t base);

} // namespace features::car_news
