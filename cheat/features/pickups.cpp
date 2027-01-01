#include "pickups.h"
#include "autopilot.h"
#include "farm.h"
#include "rivals.h"
#include "../game/car.h"
#include "../game/collectible.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/memory.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <utility>

bool features::pickups::enabled = false;

namespace {

using Create_t       = uintptr_t(*)(uintptr_t self, void* a2, void* a3, void* a4, void* a5,
                                    int32_t complete);
using Destroy_t      = uintptr_t(*)(uintptr_t self, uint8_t flags);
using SteerToPoint_t = int64_t(*)(uintptr_t driver, float* steer, float* drift);

constexpr float kFar = std::numeric_limits<float>::max();

// What the car can still reach, in metres, seconds and m/s.
constexpr float kMinSpeed        = 8.0f;
constexpr float kNearest         = 3.0f;
constexpr float kLongestLook     = 2.0f;
constexpr float kFromRoad        = 12.0f;   // to either side of the line the AI drives along
constexpr float kMaxSideways     = 12.0f;   // m/s2 it takes to get over there in time
constexpr float kOtherLevel      = 3.0f;
constexpr float kOtherLevelSlope = 0.06f;   // more is allowed further away, where the road can climb
constexpr float kLinedUp         = 2.0f;
constexpr float kCloseBy         = 80.0f;

// When an item counts as missed, and when a lap has passed since.
constexpr float kPassedWithin = 40.0f;
constexpr float kPassedBy     = 25.0f;
constexpr float kNextLap      = 250.0f;

// Which items belong to a road.
constexpr float kRoadside       = 12.0f;
constexpr float kRoadsideHeight = 6.0f;

// Why an item was not aimed at when it first came close enough.
struct Skipped {
    const char* reason = nullptr;
    float       ahead  = 0.0f;
    float       side   = 0.0f;
};

struct Item {
    uintptr_t                      collectible;
    game::collectible::Placeholder placeholder;
    float                          closest  = kFar;
    bool                           waiting  = false;   // could be picked up at the last step
    bool                           aimed_at = false;
    bool                           reported = false;
    Skipped                        skipped{};
};

struct Aim {
    uintptr_t collectible = 0;
    Vec3      offset{};      // from the car
    float     ahead = 0.0f;
    float     side  = 0.0f;
};

Create_t               o_create  = nullptr;
Destroy_t              o_destroy = nullptr;
SteerToPoint_t         s_steer_to_point = nullptr;
std::atomic<uintptr_t> s_player_car{0};
std::atomic<bool>      s_wrecked{false};
std::atomic<bool>      s_finished{false};
std::atomic<bool>      s_holding{false};

// The game may load and unload a track on other threads.
std::mutex             s_mutex;
std::vector<Item>      s_items;
uintptr_t              s_aimed_at  = 0;

float distance(const Vec3& a, const Vec3& b) {
    return std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
}

uintptr_t hk_create(uintptr_t self, void* a2, void* a3, void* a4, void* a5, int32_t complete) {
    hookguard::Scope guard;
    const uintptr_t collectible = o_create(self, a2, a3, a4, a5, complete);
    game::collectible::Placeholder placeholder{};
    if (!collectible || !game::collectible::placeholder(collectible, placeholder))
        return collectible;
    std::lock_guard<std::mutex> lock(s_mutex);
    s_items.push_back({ .collectible = collectible, .placeholder = placeholder });
    return collectible;
}

uintptr_t hk_destroy(uintptr_t self, uint8_t flags) {
    hookguard::Scope guard;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        std::erase_if(s_items, [self](const Item& i) { return i.collectible == self; });
        if (s_aimed_at == self) s_aimed_at = 0;
    }
    return o_destroy(self, flags);
}

void log_items() {
    std::map<std::pair<int, int>, int> kinds;
    for (const Item& item : s_items) ++kinds[{ item.placeholder.type, item.placeholder.item }];
    for (const auto& [kind, count] : kinds)
        logger::write("[pickups] %d spot(s) of type %d with item %d\n", count, kind.first,
                      kind.second);
}

void skip(Item& item, const char* reason, float ahead, float side) {
    if (!item.skipped.reason) item.skipped = { reason, ahead, side };
}

void log_result(const Item& item, const char* result, float away) {
    const Skipped& skipped = item.skipped;
    logger::write("[pickups] item %d of a spot of type %d %s, %.1f m away%s\n",
                  item.placeholder.item, item.placeholder.type, result, away, item.aimed_at ? ", aimed at" : "");
    if (skipped.reason)
        logger::write("[pickups]   %s at first, %.0f m ahead and %.0f m to the side\n",
                      skipped.reason, skipped.ahead, skipped.side);
}

void follow(Item& item, const Vec3& car) {
    const bool  waiting = game::collectible::can_be_picked_up(item.collectible);
    const float away    = distance(car, game::collectible::position(item.collectible));
    if (item.waiting && !waiting && game::collectible::picked_up(item.collectible))
        log_result(item, "picked up", away);
    item.waiting = waiting;
    if (away > kNextLap) {
        item.closest  = kFar;
        item.aimed_at = item.reported = false;
        item.skipped  = {};
    }
    if (!waiting || item.reported) return;
    item.closest = std::min(item.closest, away);
    if (item.closest > kPassedWithin || away < item.closest + kPassedBy) return;
    item.reported = true;
    log_result(item, "missed", item.closest);
}

// Whether the car can get to an item without leaving the road the AI follows.
bool reachable(Item& target, const Vec3& car, const Vec3& velocity, const Vec3& road, Aim& aim) {
    const Vec3  item  = game::collectible::position(target.collectible);
    const float speed = std::hypot(velocity.x, velocity.y);
    const Vec3  to{ item.x - car.x, item.y - car.y, item.z - car.z };
    const float ahead = (to.x * velocity.x + to.y * velocity.y) / speed;
    const float side  = (velocity.x * to.y - velocity.y * to.x) / speed;
    const float time  = ahead / speed;
    if (ahead < kNearest || time > kLongestLook) return false;
    if (2.0f * std::fabs(side) / (time * time) > kMaxSideways) {
        skip(target, "too sharp a turn", ahead, side);
        return false;
    }
    if (std::fabs(to.z - velocity.z * time) > kOtherLevel + kOtherLevelSlope * ahead) {
        skip(target, "on another level", ahead, side);
        return false;
    }

    const float road_x      = road.x - car.x;
    const float road_y      = road.y - car.y;
    const float road_length = std::hypot(road_x, road_y);
    if (road_length < 1.0f ||
        std::fabs(road_x * to.y - road_y * to.x) / road_length > kFromRoad) {
        skip(target, "too far from the road", ahead, side);
        return false;
    }
    aim = { target.collectible, to, ahead, side };
    return true;
}

// Stays with the item it already aims at, so that two side by side do not split the difference.
Aim choose(const Vec3& car, const Vec3& velocity, const Vec3& road) {
    Aim best;
    for (Item& item : s_items) {
        Aim aim;
        if (!game::collectible::can_be_picked_up(item.collectible) ||
            !reachable(item, car, velocity, road, aim))
            continue;
        if (item.collectible == s_aimed_at) return aim;
        if (!best.collectible || aim.ahead < best.ahead) best = aim;
    }
    return best;
}

Aim aim_from(uintptr_t car, const Vec3& road) {
    const Vec3 velocity = game::car::velocity(car);
    const Vec3 position = game::car::position(car);
    const char* const busy = s_wrecked.load() ? "wrecked"
                             : std::hypot(velocity.x, velocity.y) < kMinSpeed ? "too slow"
                             : game::car::is_jumping(car)                     ? "in the air"
                                                                              : nullptr;
    std::lock_guard<std::mutex> lock(s_mutex);
    if (busy) {
        s_aimed_at = 0;
        for (Item& item : s_items) {
            const float away = distance(position, game::collectible::position(item.collectible));
            if (away < kCloseBy) skip(item, busy, away, 0.0f);
        }
        return {};
    }
    const Aim aim = choose(position, velocity, road);
    s_aimed_at    = aim.collectible;
    for (Item& item : s_items)
        if (item.collectible == aim.collectible) item.aimed_at = true;
    return aim;
}

float distance_from_above(const Vec3& point, const Vec3& from, const Vec3& to, float& height) {
    const float x      = to.x - from.x;
    const float y      = to.y - from.y;
    const float length = x * x + y * y;
    const float along  = length > 0.0f
        ? std::clamp(((point.x - from.x) * x + (point.y - from.y) * y) / length, 0.0f, 1.0f)
        : 0.0f;
    height = std::fabs(point.z - (from.z + (to.z - from.z) * along));
    return std::hypot(point.x - (from.x + x * along), point.y - (from.y + y * along));
}

} // namespace

void features::pickups::install_hook(uintptr_t base) {
    game::collectible::init(base);
    const uintptr_t steer_to_point = base + offsets::AI_STEER_TO_POINT_RVA;
    if (!mem::is_executable_address(base, steer_to_point)) {
        logger::write("[pickups] no usable steering function on this build\n");
        return;
    }
    // An item whose end goes unnoticed would be a dangling pointer, so that hook comes first.
    if (hook::create("destroy_collectible", base, offsets::DESTROY_COLLECTIBLE_RVA, hk_destroy,
                     &o_destroy) &&
        hook::create("create_collectible", base, offsets::CREATE_COLLECTIBLE_RVA, hk_create,
                     &o_create))
        s_steer_to_point = reinterpret_cast<SteerToPoint_t>(steer_to_point);
}

bool features::pickups::available() { return s_steer_to_point && rivals::available(); }

bool features::pickups::active() {
    return enabled && s_steer_to_point && (autopilot::enabled || farm::driving());
}

bool features::pickups::lining_up() { return s_holding.load(); }

void features::pickups::race_over() { s_finished.store(true); }

void features::pickups::set_wrecked(bool wrecked) { s_wrecked.store(wrecked); }

bool features::pickups::steer(uintptr_t driver, uintptr_t car, float& value) {
    const uintptr_t player = s_player_car.load();
    if (!player || car != player) return false;

    // The point the AI steers at and the direction of the road there.
    struct Target {
        Vec3 point;
        Vec3 direction;
    };
    static_assert(offsetof(Target, direction) ==
                  offsets::AI_DRIVER_DIRECTION - offsets::AI_DRIVER_TARGET);
    const uintptr_t address = driver + offsets::AI_DRIVER_TARGET;
    Target road{};
    Aim    aim;
    if (active() && mem::safe_read(address, &road, sizeof(road))) aim = aim_from(car, road.point);
    s_holding.store(aim.collectible && std::fabs(aim.side) > kLinedUp);
    if (!aim.collectible) return false;

    const Vec3  position = game::car::position(car);
    const float length   = std::hypot(aim.offset.x, aim.offset.y, aim.offset.z);
    const Target item{
        { position.x + aim.offset.x, position.y + aim.offset.y, position.z + aim.offset.z },
        { aim.offset.x / length, aim.offset.y / length, aim.offset.z / length } };
    float wanted = 0.0f, drift = 0.0f;
    mem::write(address, item);
    s_steer_to_point(driver, &wanted, &drift);
    mem::write(address, road);
    if (!std::isfinite(wanted)) return false;
    value = std::clamp(wanted, -1.0f, 1.0f);
    return true;
}

std::vector<uintptr_t> features::pickups::along(const std::vector<Vec3>& points) {
    std::vector<uintptr_t> found;
    std::lock_guard<std::mutex> lock(s_mutex);
    for (const Item& item : s_items) {
        const Vec3 position = game::collectible::position(item.collectible);
        for (size_t i = 1; i < points.size(); ++i) {
            float height = 0.0f;
            if (distance_from_above(position, points[i - 1], points[i], height) > kRoadside ||
                height > kRoadsideHeight)
                continue;
            found.push_back(item.collectible);
            break;
        }
    }
    return found;
}

int32_t features::pickups::left(const std::vector<uintptr_t>& collectibles) {
    std::lock_guard<std::mutex> lock(s_mutex);
    return static_cast<int32_t>(std::count_if(
        s_items.begin(), s_items.end(), [&collectibles](const Item& item) {
            // The game only makes an item available once the car is within 300 m of it.
            return std::find(collectibles.begin(), collectibles.end(), item.collectible) !=
                       collectibles.end() &&
                   !game::collectible::picked_up(item.collectible);
        }));
}

void features::pickups::tick(uintptr_t car, bool new_race) {
    s_player_car.store(car);
    if (new_race) {
        s_wrecked.store(false);
        s_finished.store(false);
    }
    if (!active() || !car) s_holding.store(false);

    std::lock_guard<std::mutex> lock(s_mutex);
    if (new_race) {
        s_aimed_at  = 0;
        for (Item& item : s_items) {
            item.closest = kFar;
            item.waiting = item.aimed_at = item.reported = false;
            item.skipped = {};
        }
        log_items();
    }
    // Behind the results screen the car drives on.
    if (!active() || !car || s_finished.load()) return;
    const Vec3 position = game::car::position(car);
    for (Item& item : s_items)
        follow(item, position);
}
