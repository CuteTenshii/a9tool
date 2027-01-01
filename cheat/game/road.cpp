#include "road.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include <cstring>

namespace {

// More than any road should have, so that misread data is not taken for one.
constexpr size_t kMaxSuccessors = 16;
constexpr size_t kMaxPoints     = 4096;

} // namespace

uintptr_t game::road::find(void* track, Id id) {
    return mem::vcall<uintptr_t>(track, offsets::TRACK_VT_ROAD, &id);
}

game::road::Id game::road::id_of(uintptr_t road) {
    Id id = NONE;
    mem::safe_read(road + offsets::ROAD_ID, &id, sizeof(id));
    return id;
}

std::vector<game::road::Id> game::road::successors(uintptr_t road) {
    uintptr_t range[2] = {};
    if (!road || !mem::safe_read(road + offsets::ROAD_SUCCESSORS, range, sizeof(range)) ||
        range[1] <= range[0])
        return {};
    const size_t count = (range[1] - range[0]) / sizeof(Id);
    if (count > kMaxSuccessors) return {};
    std::vector<Id> ids(count);
    if (!mem::safe_read(range[0], ids.data(), count * sizeof(Id))) return {};
    return ids;
}

std::vector<Vec3> game::road::points(uintptr_t road) {
    uintptr_t range[2] = {};
    if (!road || !mem::safe_read(road + offsets::ROAD_POINTS, range, sizeof(range)) ||
        range[1] <= range[0])
        return {};
    const size_t count = (range[1] - range[0]) / offsets::ROAD_POINT_STRIDE;
    if (count > kMaxPoints) return {};
    std::vector<uint8_t> raw(count * offsets::ROAD_POINT_STRIDE);
    if (!mem::safe_read(range[0], raw.data(), raw.size())) return {};
    std::vector<Vec3> result(count);
    for (size_t i = 0; i < count; ++i)
        std::memcpy(&result[i],
                    raw.data() + i * offsets::ROAD_POINT_STRIDE + offsets::ROAD_POINT_POSITION,
                    sizeof(Vec3));
    return result;
}

game::road::Id game::road::current(uintptr_t driver) {
    uintptr_t route = 0;
    Id        id    = NONE;
    if (!mem::safe_read(driver + offsets::AI_DRIVER_ROUTE, &route, sizeof(route)) || !route ||
        !mem::safe_read(route + offsets::ROUTE_CURRENT_ROAD, &id, sizeof(id)))
        return NONE;
    return id;
}
