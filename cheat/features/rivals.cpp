#include "features.h"
#include "../game/car.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <vector>

bool    features::rivals::dumb_enabled = false;
int32_t features::rivals::dumbness     = 50;

namespace {

struct Steering {
    bool  drift;
    float steer;   // -1 to 1
};
static_assert(offsetof(Steering, drift) == offsets::AI_STEERING_DRIFT);
static_assert(offsetof(Steering, steer) == offsets::AI_STEERING_VALUE);

using Steer_t = Steering*(*)(uintptr_t driver, Steering* out, void* a3, void* a4);

constexpr double kTwoPi = 6.283185307179586;
// What is left of the AI's own steering at the highest setting.
constexpr float  kLeastControl = 0.4f;

// In metres. A weaving car right ahead blocks the player, above all on the starting grid.
constexpr float kPassed      = 10.0f;
constexpr float kInTheWay    = 60.0f;
constexpr float kOutOfTheWay = 120.0f;
constexpr float kMovingSpeed = 2.0f;   // m/s: below it the player has no direction yet

Steer_t                o_steer  = nullptr;
bool                   s_hooked = false;
std::atomic<bool>      s_solo_race{false};
std::atomic<uintptr_t> s_player_car{0};
std::atomic<int64_t>   s_time_us{0};

std::mutex             s_mutex;
std::vector<uintptr_t> s_logged;   // cars already in the log for this race
Vec3                   s_player_position{};
Vec3                   s_player_velocity{};

void log_once(uintptr_t car) {
    std::lock_guard<std::mutex> lock(s_mutex);
    if (std::find(s_logged.begin(), s_logged.end(), car) != s_logged.end()) return;
    s_logged.push_back(car);
    logger::write("[rivals] car %p steers badly, %d so far in this race\n",
                  reinterpret_cast<void*>(car), static_cast<int>(s_logged.size()));
}

// Two waves of its own per car, in race time so that the speed hack does not change them.
float weave(uintptr_t car) {
    const uint64_t hash   = (car >> 4) * 0x9e3779b97f4a7c15ull;
    const double   phase  = static_cast<double>(hash >> 48) / 65536.0 * kTwoPi;
    const double   period = 2.5 + static_cast<double>((hash >> 32) & 0xffff) / 65536.0 * 2.5;
    const double   t      = static_cast<double>(s_time_us.load()) / 1e6;
    return static_cast<float>(0.7 * std::sin(kTwoPi * t / period + phase) +
                              0.3 * std::sin(kTwoPi * t / (period * 0.37) + 2.0 * phase));
}

// 0 for a rival in the player's way, 1 for one that may weave freely.
float freedom(uintptr_t car) {
    Vec3 player{}, velocity{};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        player   = s_player_position;
        velocity = s_player_velocity;
    }
    const Vec3  rival    = game::car::position(car);
    const float x        = rival.x - player.x;
    const float y        = rival.y - player.y;
    const float z        = rival.z - player.z;
    const float distance = std::sqrt(x * x + y * y + z * z);
    const float speed    = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y +
                                     velocity.z * velocity.z);
    if (speed >= kMovingSpeed &&
        (x * velocity.x + y * velocity.y + z * velocity.z) / speed < -kPassed)
        return 1.0f;
    return std::clamp((distance - kInTheWay) / (kOutOfTheWay - kInTheWay), 0.0f, 1.0f);
}

Steering* hk_steer(uintptr_t driver, Steering* out, void* a3, void* a4) {
    hookguard::Scope guard;
    Steering* const steering = o_steer(driver, out, a3, a4);
    const uintptr_t car      = game::car::from_driver(driver);
    if (!features::rivals::is_dumb(car)) {
        features::speedrun::look_ahead(driver, car);
        const bool to_item = features::pickups::steer(driver, car, steering->steer);
        steering->drift    = features::speedrun::filter_drift(driver, car,
                                                              steering->drift && !to_item);
        return steering;
    }

    const float amount = static_cast<float>(features::rivals::dumbness) / 100.0f * freedom(car);
    if (amount <= 0.0f) return steering;
    log_once(car);
    const float control = 1.0f - (1.0f - kLeastControl) * amount;
    steering->steer = std::clamp(steering->steer * control + weave(car) * amount, -1.0f, 1.0f);
    return steering;
}

} // namespace

void features::rivals::install_hook(uintptr_t base) {
    s_hooked = hook::create("ai_steer", base, offsets::AI_STEER_RVA, hk_steer, &o_steer);
}

bool features::rivals::available() { return s_hooked && speedrun::available(); }

bool features::rivals::is_dumb(uintptr_t car) {
    const uintptr_t player = s_player_car.load();
    return dumb_enabled && s_solo_race.load() && car && player && car != player;
}

void features::rivals::race_starting() {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_logged.clear();
    s_time_us    = 0;
    s_player_car = 0;
    s_solo_race  = true;
}

void features::rivals::race_over() { s_solo_race = false; }

bool features::rivals::solo_race() { return s_solo_race.load(); }

void features::rivals::tick(uintptr_t player_car, int64_t delta_us) {
    if (player_car) {
        const Vec3 position = game::car::position(player_car);
        const Vec3 velocity = game::car::velocity(player_car);
        std::lock_guard<std::mutex> lock(s_mutex);
        s_player_position = position;
        s_player_velocity = velocity;
    }
    s_player_car = player_car;
    if (delta_us > 0) s_time_us += delta_us;
}
