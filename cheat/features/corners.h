#pragma once
#include "../utils/math.h"
#include <vector>

// How fast a car may go on a stretch of road without missing one of its corners.
namespace features::corners {

struct Limit {
    float speed;        // m/s, now: above it the car cannot slow down in time without nitro
    float corner_speed; // m/s, in the corner that sets the limit
    float distance;     // meters to that corner
};

// The path starts at the car, which still has to turn from its own direction into the road's.
// A path without corners gives an infinite speed.
Limit limit(const std::vector<Vec3>& path, const Vec3& velocity);

} // namespace features::corners
