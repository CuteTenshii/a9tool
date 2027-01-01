#pragma once
#include "../utils/math.h"
#include <cstdint>
#include <vector>

// The roads that a track is made of. Anything that cannot be read comes back empty.
namespace game::road {

// Only unique on its own track.
using Id = int64_t;
constexpr Id NONE = -1;

// The track's road with this id. The functions below take what it returns, or 0.
uintptr_t find(void* track, Id id);

Id              id_of(uintptr_t road);
std::vector<Id> successors(uintptr_t road);

// Along the road, from its start to its end.
std::vector<Vec3> points(uintptr_t road);

// The road the game has an AI driver's car on.
Id current(uintptr_t driver);

} // namespace game::road
