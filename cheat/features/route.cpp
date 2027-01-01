#include "route.h"
#include "config.h"
#include "drive_log.h"
#include "pickups.h"
#include "speedrun.h"
#include "../game/car.h"
#include "../offsets.h"
#include "../utils/binfile.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/memory.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <vector>

bool features::route::fastest_enabled = false;

namespace {

using RoadId = int64_t;
using ChooseRoad_t = RoadId*(*)(uintptr_t driver, RoadId* out, void* track, uintptr_t road);

constexpr RoadId kNoRoad = -1;
// More than any track should have, so that misread data cannot keep the search going.
constexpr size_t kMaxRoads      = 1024;
constexpr size_t kMaxSuccessors = 16;
constexpr size_t kMaxPoints     = 4096;
// Fitted to logged races: turning by one degree takes as long as this much straight road.
constexpr float kMetersPerDegree = 0.5f;
// Headings are taken over legs of this length, because closer points only add noise.
constexpr float kLegMeters = 30.0f;
// Less than this is within the error of the estimate.
constexpr float kMinGain = 5.0f;
constexpr float kDegrees = 57.29578f;
// What a wreck costs: about 2 s, as straight road.
constexpr float kWreckMeters = 130.0f;
// Further from its road than this, the car is somewhere the plan does not cover.
constexpr float  kOffRoadMeters = 80.0f;
constexpr size_t kMaxRoadsAhead = 32;
constexpr char     kFileName[] = "a9tool_roads.bin";
constexpr uint32_t kFileFormat = 0x31445241;   // "ARD1"

using Point = Vec3;

// Kept between sessions. Counts a road once per race, however many laps there are.
struct History {
    uint64_t road;   // Road::key
    int32_t  drives;
    int32_t  wrecks;
};

struct Road {
    RoadId              id;
    uint64_t            key           = 0;      // from its shape: ids repeat on every track
    float               risk          = 0.0f;   // meters that its wrecks are likely to cost
    float               meters        = 0.0f;
    float               degrees       = 0.0f;   // every turn on it added up
    float               start_heading = 0.0f;
    float               end_heading   = 0.0f;
    std::vector<RoadId> successors;
    std::vector<uintptr_t> items{};            // what events put on it
};

// A road of the way the AI has planned.
struct PlannedRoad {
    RoadId             id;
    RoadId             next = kNoRoad;
    std::vector<Point> points;
};

struct Way {
    float meters  = 0.0f;
    float degrees = 0.0f;
    float risk    = 0.0f;

    float cost() const { return meters + degrees * kMetersPerDegree + risk; }
};

struct Step {
    RoadId id;
    Way    way;   // to the start of this road
    bool   done;
};

// The end of the track or, on a circuit, the fork itself one lap later.
struct Goal {
    RoadId id = kNoRoad;
    Way    way;
};

ChooseRoad_t           o_choose_road = nullptr;
bool                   s_hooked      = false;
std::atomic<uintptr_t> s_player_car{0};
std::atomic<uint32_t>  s_race{0};
std::atomic<uint32_t>  s_wrecked_race{0};   // the last race with a wreck not recorded yet

// Only the hook uses these, for the player's car.
uint32_t            s_seen_race   = 0;
void*               s_seen_track  = nullptr;
RoadId              s_last_road = kNoRoad;
std::vector<RoadId> s_logged_forks;
std::vector<RoadId> s_logged_detours;
std::vector<Road>   s_roads;
std::vector<RoadId>   s_planned;
std::vector<uint64_t> s_driven;             // keys, this race
std::vector<uint64_t> s_wrecked;            // keys, this race
uint64_t              s_current_key = 0;    // the last planned road the car was on
std::vector<History>  s_history;

std::mutex               s_plan_mutex;
std::vector<PlannedRoad> s_plan;
RoadId                   s_plan_road = kNoRoad;   // where the car last was in the plan

template<typename T>
bool contains(const std::vector<T>& list, const T& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

History& history_of(uint64_t key) {
    const auto known = std::find_if(s_history.begin(), s_history.end(),
                                    [key](const History& h) { return h.road == key; });
    if (known != s_history.end()) return *known;
    s_history.push_back({ key, 0, 0 });
    return s_history.back();
}

void load_history() {
    char path[MAX_PATH];
    binfile::Reader file;
    if (!features::config::file_path(kFileName, path, sizeof(path)) || !file.load(path, kFileFormat))
        return;
    History h{};
    s_history.clear();
    while (file.get(h.road) && file.get(h.drives) && file.get(h.wrecks)) s_history.push_back(h);
    logger::write("[route] loaded the wrecks of %d road(s)\n", static_cast<int>(s_history.size()));
}

void save_history() {
    char path[MAX_PATH];
    binfile::Writer file;
    for (const History& h : s_history) {
        if (h.drives == 0) continue;
        file.put(h.road);
        file.put(h.drives);
        file.put(h.wrecks);
    }
    if (!features::config::file_path(kFileName, path, sizeof(path)) || !file.save(path, kFileFormat))
        logger::write("[route] the wrecks could not be saved\n");
}

RoadId road_id(uintptr_t road) {
    RoadId id = kNoRoad;
    mem::safe_read(road + offsets::ROAD_ID, &id, sizeof(id));
    return id;
}

std::vector<RoadId> read_successors(uintptr_t road) {
    uintptr_t range[2] = {};
    if (!road || !mem::safe_read(road + offsets::ROAD_SUCCESSORS, range, sizeof(range)) ||
        range[1] <= range[0])
        return {};
    const size_t count = (range[1] - range[0]) / sizeof(RoadId);
    if (count > kMaxSuccessors) return {};
    std::vector<RoadId> ids(count);
    if (!mem::safe_read(range[0], ids.data(), count * sizeof(RoadId))) return {};
    return ids;
}

std::vector<Point> read_points(uintptr_t road) {
    uintptr_t range[2] = {};
    if (!road || !mem::safe_read(road + offsets::ROAD_POINTS, range, sizeof(range)) ||
        range[1] <= range[0])
        return {};
    const size_t count = (range[1] - range[0]) / offsets::ROAD_POINT_STRIDE;
    if (count > kMaxPoints) return {};
    std::vector<uint8_t> raw(count * offsets::ROAD_POINT_STRIDE);
    if (!mem::safe_read(range[0], raw.data(), raw.size())) return {};
    std::vector<Point> points(count);
    for (size_t i = 0; i < count; ++i)
        std::memcpy(&points[i],
                    raw.data() + i * offsets::ROAD_POINT_STRIDE + offsets::ROAD_POINT_POSITION,
                    sizeof(Point));
    return points;
}

float distance(const Point& a, const Point& b) {
    return std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
}

// Seen from above, in degrees.
float heading(const Point& from, const Point& to) {
    return std::atan2(to.y - from.y, to.x - from.x) * kDegrees;
}

float turn(float from, float to) { return std::fabs(std::remainder(to - from, 360.0f)); }

// FNV-1a over what tells one road from another, 0 for a road without points.
uint64_t key_of(RoadId id, const std::vector<Point>& points) {
    if (points.empty()) return 0;
    uint64_t hash = 0xcbf29ce484222325ull;
    const auto add = [&hash](const void* data, size_t size) {
        for (size_t i = 0; i < size; ++i)
            hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 0x100000001b3ull;
    };
    const uint64_t count = points.size();
    add(&id, sizeof(id));
    add(&count, sizeof(count));
    add(&points.front(), sizeof(Point));
    add(&points.back(), sizeof(Point));
    return hash;
}

void measure(Road& road, const std::vector<Point>& points) {
    if (points.size() < 2) return;
    std::vector<Point> corners{ points.front() };
    float leg = 0.0f;
    for (size_t i = 1; i < points.size(); ++i) {
        const float step = distance(points[i - 1], points[i]);
        road.meters += step;
        leg         += step;
        if (leg >= kLegMeters) {
            corners.push_back(points[i]);
            leg = 0.0f;
        }
    }
    // What is left over is too short for a heading of its own, so the last leg takes it in.
    if (leg > 0.0f) {
        if (corners.size() > 1 && leg < kLegMeters * 0.5f) corners.back() = points.back();
        else corners.push_back(points.back());
    }
    if (corners.size() < 2) return;
    road.start_heading = road.end_heading = heading(corners[0], corners[1]);
    for (size_t i = 2; i < corners.size(); ++i) {
        const float next = heading(corners[i - 1], corners[i]);
        road.degrees    += turn(road.end_heading, next);
        road.end_heading = next;
    }
}

// Roads do not change during a race, so each one is only read once.
Road road_of(void* track, RoadId id) {
    const auto known = std::find_if(s_roads.begin(), s_roads.end(),
                                    [id](const Road& r) { return r.id == id; });
    if (known != s_roads.end()) return *known;
    const uintptr_t object = mem::vcall<uintptr_t>(track, offsets::TRACK_VT_ROAD, &id);
    Road road{ .id = id, .successors = read_successors(object) };
    const std::vector<Point> points = read_points(object);
    measure(road, points);
    road.key   = key_of(id, points);
    road.items = features::pickups::along(points);
    if (road.key) {
        // One more drive than there were, so that a single wreck does not count as certain.
        const History& past = history_of(road.key);
        road.risk = kWreckMeters * static_cast<float>(past.wrecks) /
                    static_cast<float>(past.drives + 1);
    }
    s_roads.push_back(road);
    return road;
}

void visit(std::vector<Step>& steps, RoadId id, const Way& way) {
    const auto known = std::find_if(steps.begin(), steps.end(),
                                    [id](const Step& s) { return s.id == id; });
    if (known == steps.end()) {
        if (steps.size() < kMaxRoads) steps.push_back({ id, way, false });
    } else if (!known->done && way.cost() < known->way.cost()) {
        known->way = way;
    }
}

// Dijkstra over a road that leaves the fork and everything behind it.
Goal best_way(void* track, RoadId from, const Road& fork) {
    std::vector<Step> steps{
        { from, { 0.0f, turn(fork.end_heading, road_of(track, from).start_heading), 0.0f },
          false } };
    Goal end;
    for (;;) {
        Step* next = nullptr;
        for (Step& s : steps)
            if (!s.done && (!next || s.way.cost() < next->way.cost())) next = &s;
        if (!next) return end;
        next->done = true;
        const Step here = *next;
        if (here.id == fork.id) return { fork.id, here.way };

        const Road road = road_of(track, here.id);
        const Way  done{ here.way.meters + road.meters, here.way.degrees + road.degrees,
                         here.way.risk + road.risk };
        if (road.successors.empty() && (end.id == kNoRoad || done.cost() < end.way.cost()))
            end = { here.id, done };
        for (const RoadId id : road.successors)
            visit(steps, id,
                  { done.meters,
                    done.degrees + turn(road.end_heading, road_of(track, id).start_heading),
                    done.risk });
    }
}

// Reports whether this is the first time in a race that a fork is seen.
bool first_time(RoadId fork) {
    if (contains(s_logged_forks, fork)) return false;
    s_logged_forks.push_back(fork);
    return true;
}

// The way that should take the least time, or the game's own choice when no other leads to
// the same place clearly faster.
RoadId fastest_road(void* track, const Road& fork, RoadId chosen) {
    const bool log  = features::drive_log::enabled && first_time(fork.id);
    const Goal game = best_way(track, chosen, fork);
    RoadId     best = chosen;
    float      cost = game.way.cost() - kMinGain;
    for (const RoadId id : fork.successors) {
        const Goal goal = id == chosen ? game : best_way(track, id, fork);
        if (log)
            logger::write("[route] fork at road %lld: by %lld it is %.0f m, %.0f degrees and "
                          "%.0f m of wrecks to road %lld%s\n",
                          static_cast<long long>(fork.id), static_cast<long long>(id),
                          goal.way.meters, goal.way.degrees, goal.way.risk,
                          static_cast<long long>(goal.id),
                          id == chosen ? " (the game's choice)" : "");
        if (goal.id != kNoRoad && goal.id == game.id && goal.way.cost() < cost) {
            best = id;
            cost = goal.way.cost();
        }
    }
    if (log && best == chosen)
        logger::write("[route] fork at road %lld: keeping the game's choice, %lld\n",
                      static_cast<long long>(fork.id), static_cast<long long>(best));
    else if (log)
        logger::write("[route] fork at road %lld: %lld should save as much time as %.0f m, %s\n",
                      static_cast<long long>(fork.id), static_cast<long long>(best),
                      game.way.cost() - cost,
                      features::route::fastest_enabled ? "taking it" : "option is off");
    return best;
}

struct ItemCount {
    RoadId  id;
    int32_t items;
};

// The most items the car can pass from the start of a road to the end of the lap or the track.
int32_t most_items(void* track, RoadId from, RoadId fork, std::vector<ItemCount>& counted) {
    if (from == fork || counted.size() >= kMaxRoads) return 0;
    for (const ItemCount& c : counted)
        if (c.id == from) return c.items;
    // Counts as empty until it is done, which ends a loop that does not pass the fork.
    const size_t index = counted.size();
    counted.push_back({ from, 0 });
    const Road road = road_of(track, from);
    int32_t    rest = 0;
    for (const RoadId id : road.successors)
        rest = std::max(rest, most_items(track, id, fork, counted));
    return counted[index].items = features::pickups::left(road.items) + rest;
}

// Another road than the preferred one only when it leads to the same place past more items.
RoadId road_with_most_items(void* track, const Road& fork, RoadId preferred) {
    std::vector<ItemCount> counted;
    const RoadId  goal  = best_way(track, preferred, fork).id;
    const int32_t usual = most_items(track, preferred, fork.id, counted);
    RoadId        best  = preferred;
    int32_t       most  = usual;
    for (const RoadId id : fork.successors) {
        const int32_t items = most_items(track, id, fork.id, counted);
        if (items <= most || best_way(track, id, fork).id != goal) continue;
        best = id;
        most = items;
    }
    if (best != preferred && !contains(s_logged_detours, fork.id)) {
        s_logged_detours.push_back(fork.id);
        logger::write("[route] fork at road %lld: %lld for %d item(s) instead of %d\n",
                      static_cast<long long>(fork.id), static_cast<long long>(best), most, usual);
    }
    return best;
}

// The wreck belongs to the road that was chosen: a car about to hit something can be taken
// for being on the road next to it.
void record_wreck() {
    if (s_wrecked_race.load() != s_seen_race || !s_wrecked_race.exchange(0)) return;
    if (!s_current_key || contains(s_wrecked, s_current_key)) return;
    s_wrecked.push_back(s_current_key);
    History& past = history_of(s_current_key);
    ++past.wrecks;
    save_history();
    const auto road = std::find_if(s_roads.begin(), s_roads.end(),
                                   [](const Road& r) { return r.key == s_current_key; });
    logger::write("[route] wrecked on road %lld: %d wreck(s) in %d race(s)\n",
                  road == s_roads.end() ? -1ll : static_cast<long long>(road->id),
                  static_cast<int>(past.wrecks), static_cast<int>(past.drives));
}

RoadId current_road(uintptr_t driver) {
    uintptr_t route = 0;
    RoadId    id    = kNoRoad;
    if (!mem::safe_read(driver + offsets::AI_DRIVER_ROUTE, &route, sizeof(route)) || !route ||
        !mem::safe_read(route + offsets::ROUTE_CURRENT_ROAD, &id, sizeof(id)))
        return kNoRoad;
    return id;
}

// Needs s_plan_mutex.
PlannedRoad* find_planned(RoadId id) {
    const auto known = std::find_if(s_plan.begin(), s_plan.end(),
                                    [id](const PlannedRoad& r) { return r.id == id; });
    return known == s_plan.end() ? nullptr : &*known;
}

void plan(void* track, RoadId from, RoadId next) {
    std::lock_guard<std::mutex> lock(s_plan_mutex);
    for (const RoadId id : { from, next })
        if (id != kNoRoad && !find_planned(id))
            s_plan.push_back({ .id = id, .points = read_points(mem::vcall<uintptr_t>(
                                             track, offsets::TRACK_VT_ROAD, &id)) });
    if (PlannedRoad* const road = find_planned(from)) road->next = next;
}

struct Nearest {
    size_t index  = 0;
    float  meters = kOffRoadMeters;
};

Nearest nearest(const std::vector<Point>& points, const Point& position) {
    Nearest result;
    for (size_t i = 0; i < points.size(); ++i) {
        const float meters = distance(points[i], position);
        if (meters < result.meters) result = { i, meters };
    }
    return result;
}

void enter_road(void* track, uintptr_t driver) {
    const RoadId id = current_road(driver);
    if (id == kNoRoad || id == s_last_road) return;
    s_last_road = id;
    const bool planned = s_planned.empty() || contains(s_planned, id);
    if (features::drive_log::enabled)
        logger::write("[route] on road %lld%s\n", static_cast<long long>(id),
                      planned ? "" : " (not planned)");
    if (!planned) return;
    s_current_key = road_of(track, id).key;
    if (!s_current_key || contains(s_driven, s_current_key)) return;
    s_driven.push_back(s_current_key);
    ++history_of(s_current_key).drives;
}

RoadId* hk_choose_road(uintptr_t driver, RoadId* out, void* track, uintptr_t road) {
    hookguard::Scope guard;
    RoadId* const   result = o_choose_road(driver, out, track, road);
    const uintptr_t player = s_player_car.load();
    const bool      collect = features::pickups::active();
    if ((!features::route::fastest_enabled && !features::drive_log::enabled && !collect &&
         !features::speedrun::enabled) || !player || game::car::from_driver(driver) != player)
        return result;

    record_wreck();
    const uint32_t race = s_race.load();
    if (race != s_seen_race || track != s_seen_track) {
        s_seen_race   = race;
        s_seen_track  = track;
        s_last_road = kNoRoad;
        s_logged_forks.clear();
        s_logged_detours.clear();
        s_roads.clear();
        s_planned.clear();
        s_driven.clear();
        s_wrecked.clear();
        s_current_key = 0;
        {
            std::lock_guard<std::mutex> lock(s_plan_mutex);
            s_plan.clear();
            s_plan_road = kNoRoad;
        }
        save_history();
    }
    enter_road(track, driver);

    const Road fork = road_of(track, road_id(road));
    if (fork.successors.size() < 2 || !contains(fork.successors, *result)) {
        s_planned.push_back(*result);
        plan(track, fork.id, *result);
        return result;
    }
    const RoadId best = fastest_road(track, fork, *result);
    if (features::route::fastest_enabled) *result = best;
    if (collect) *result = road_with_most_items(track, fork, *result);
    s_planned.push_back(*result);
    plan(track, fork.id, *result);
    return result;
}

} // namespace

void features::route::install_hook(uintptr_t base) {
    load_history();
    s_hooked = hook::create("ai_choose_road", base, offsets::AI_CHOOSE_ROAD_RVA, hk_choose_road,
                            &o_choose_road);
}

std::vector<Vec3> features::route::ahead(uintptr_t driver, const Vec3& position, float meters) {
    const RoadId id = current_road(driver);
    std::lock_guard<std::mutex> lock(s_plan_mutex);
    // The game can have the car on the neighbour of the road it is really following.
    const PlannedRoad* road = find_planned(id);
    if (!road || road->next == kNoRoad) {
        const PlannedRoad* const last = find_planned(s_plan_road);
        if (last) road = last;
    }
    if (!road) return {};

    Nearest start = nearest(road->points, position);
    if (const PlannedRoad* const next = find_planned(road->next)) {
        const Nearest there = nearest(next->points, position);
        if (there.meters < start.meters) {
            road  = next;
            start = there;
        }
    }
    if (start.meters >= kOffRoadMeters) return {};
    s_plan_road = road->id;

    std::vector<Vec3> path;
    float             length = 0.0f;
    size_t            index  = start.index;
    for (size_t roads = 0; road && roads < kMaxRoadsAhead; ++roads) {
        for (; index < road->points.size(); ++index) {
            const Vec3& point = road->points[index];
            if (!path.empty()) length += distance(path.back(), point);
            path.push_back(point);
            if (length >= meters) return path;
        }
        road  = find_planned(road->next);
        index = 0;
    }
    return path;
}

void features::route::wrecked() { s_wrecked_race.store(s_race.load()); }

bool features::route::available() { return s_hooked; }

void features::route::tick(uintptr_t car, bool new_race) {
    if (new_race) ++s_race;
    s_player_car.store(car);
}
