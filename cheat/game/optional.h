#pragma once
#include <cstdint>

namespace game {

// How the game returns a number that may be missing.
struct OptionalInt {
    int32_t value;
    bool    present;
};

} // namespace game
