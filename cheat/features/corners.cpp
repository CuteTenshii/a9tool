#include "corners.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {

// Measured in logged races, in m/s2: how hard a car can turn, and how it slows without nitro.
constexpr float kCornering = 28.0f;
constexpr float kCoasting  = 5.0f;

// Headings are taken over legs of this length, because closer points only add noise.
constexpr float  kLegMeters  = 15.0f;
constexpr size_t kMostLegs   = 10;    // in one corner
constexpr float  kPi         = 3.14159265f;
constexpr float  kMovingSpeed = 2.0f; // m/s: below it the car has no direction
constexpr float  kLeastTurn  = 0.02f; // radians
constexpr float  kMostTurn   = 2.6f;
// How far a car can move from the middle of the road to cut a corner.
constexpr float  kRoomMeters = 4.0f;

// Seen from above, one heading per leg.
std::vector<float> headings(const std::vector<Vec3>& path) {
    std::vector<float> result;
    if (path.empty()) return result;
    Vec3  start = path.front();
    Vec3  last  = start;
    float leg   = 0.0f;
    for (const Vec3& point : path) {
        leg += std::hypot(point.x - last.x, point.y - last.y);
        last = point;
        if (leg < kLegMeters) continue;
        // Points can be further apart than a leg.
        const float heading = std::atan2(point.y - start.y, point.x - start.x);
        const int   legs    = std::max(static_cast<int>(std::lround(leg / kLegMeters)), 1);
        result.insert(result.end(), static_cast<size_t>(legs), heading);
        start = point;
        leg   = 0.0f;
    }
    return result;
}

// The widest circle through a corner that turns this far over this many meters of road.
float radius(float meters, float turn) {
    const float half = std::cos(turn * 0.5f);
    return meters / turn + kRoomMeters * half / (1.0f - half);
}

} // namespace

features::corners::Limit features::corners::limit(const std::vector<Vec3>& path,
                                                 const Vec3& velocity) {
    constexpr float kNone = std::numeric_limits<float>::infinity();
    Limit lowest{ kNone, kNone, 0.0f };

    std::vector<float> legs    = headings(path);
    const bool         moving  = std::hypot(velocity.x, velocity.y) >= kMovingSpeed;
    const size_t       own_leg = moving ? 1 : 0;
    if (moving) legs.insert(legs.begin(), std::atan2(velocity.y, velocity.x));
    for (size_t first = 0; first < legs.size(); ++first) {
        const float distance = static_cast<float>(first - std::min(first, own_leg)) * kLegMeters;
        float       turned   = 0.0f;
        for (size_t count = 1; count <= kMostLegs && first + count < legs.size(); ++count) {
            turned += std::remainder(legs[first + count] - legs[first + count - 1], 2.0f * kPi);
            const float turn = std::min(std::fabs(turned), kMostTurn);
            if (turn < kLeastTurn) continue;
            const float squared = kCornering * radius(static_cast<float>(count) * kLegMeters, turn);
            const float speed   = std::sqrt(squared + 2.0f * kCoasting * distance);
            if (speed < lowest.speed) lowest = { speed, std::sqrt(squared), distance };
        }
    }
    return lowest;
}
