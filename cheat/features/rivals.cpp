#include "rivals.h"
#include "speedrun.h"
#include "../game/ai_steering.h"
#include "../game/car.h"
#include "../game/race.h"
#include "../utils/log.h"
#include "../utils/math.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <vector>

bool    features::rivals::dumb_enabled = false;
int32_t features::rivals::dumbness     = 50;

namespace {

constexpr double kTwoPi = 6.283185307179586;
// What is left of the AI's own steering at the highest setting.
constexpr float  kLeastControl = 0.4f;

// In metres. A weaving car right ahead blocks the player, above all on the starting grid.
constexpr float kPassed      = 10.0f;
constexpr float kInTheWay    = 60.0f;
constexpr float kOutOfTheWay = 120.0f;
constexpr float kMovingSpeed = 2.0f;   // m/s: below it the player has no direction yet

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
    const float distance = math::distance(rival, player);
    const float speed    = math::length(velocity);
    if (speed >= kMovingSpeed &&
        (x * velocity.x + y * velocity.y + z * velocity.z) / speed < -kPassed)
        return 1.0f;
    return std::clamp((distance - kInTheWay) / (kOutOfTheWay - kInTheWay), 0.0f, 1.0f);
}

} // namespace

void features::rivals::steer(uintptr_t car, float& value) {
    const float amount = static_cast<float>(dumbness) / 100.0f * freedom(car);
    if (amount <= 0.0f) return;
    log_once(car);
    const float control = 1.0f - (1.0f - kLeastControl) * amount;
    value = std::clamp(value * control + weave(car) * amount, -1.0f, 1.0f);
}

bool features::rivals::available() {
    return game::ai_steering::available() && speedrun::available();
}

bool features::rivals::is_dumb(uintptr_t car) {
    const uintptr_t player = s_player_car.load();
    return dumb_enabled && game::solo_race() && car && player && car != player;
}

void features::rivals::race_starting() {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_logged.clear();
    s_time_us    = 0;
    s_player_car = 0;
}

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
