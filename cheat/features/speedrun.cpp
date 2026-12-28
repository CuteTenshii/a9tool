#include "features.h"
#include "../game/car.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/memory.h"
#include <algorithm>
#include <atomic>
#include <cmath>

bool features::speedrun::enabled = false;

namespace {

// The game's optional: the nitro level the AI wants, or none to switch nitro off.
struct WantedLevel {
    uint8_t level;
    bool    present;
};

using ApplyNitro_t = void(*)(uintptr_t driver, const WantedLevel* wanted);

constexpr int32_t kNoBurn    = -1;
constexpr int32_t kShockwave = 3;

// A shockwave needs a completely full bar.
constexpr float kFull         = 0.999f;
constexpr float kNoLongerFull = 0.80f;

// In m/s2. Nitro is wasted on a car that is braking, and adds next to nothing near top speed.
constexpr float   kStartAcceleration = -1.0f;
constexpr float   kStopAcceleration  = 0.3f;
constexpr double  kSmoothingSeconds  = 0.25;
// The stronger levels come in a while after the burn has started.
constexpr int64_t kShortestBurnUs    = 1'000'000;

// A spin pays in nitro, so there is no point in one while the bar is almost full.
constexpr float   kSpinBelow      = 0.90f;
constexpr int64_t kSpinPauseUs    = 2'000'000;
constexpr int64_t kSpinMeasuredUs = 2'000'000;

// How far the road ahead turns away from the car's course. A drift cuts the nitro off and costs
// a quarter of the speed, and the AI keeps it up long after the corner.
constexpr float kDriftStartAngle = 30.0f;
constexpr float kDriftEndAngle   = 28.0f;
constexpr float kDegrees         = 57.29578f;

struct Burn {
    int64_t time_us     = 0;
    float   start_speed = 0.0f;
    float   points_used = 0.0f;
    int32_t top_level   = 0;
};

struct Spin {
    int64_t  since_us    = 0;
    bool     measuring   = false;
    float    start_speed = 0.0f;
    float    lowest      = 0.0f;
    float    gained      = 0.0f;
    uint64_t flags       = 0;     // every motion flag seen since the start
};

enum class Drift { None, Allowed, Blocked };

// Only the steering hook uses it, for the player's car.
struct DriftRun {
    Drift   state       = Drift::None;
    int64_t since_us    = 0;
    float   start_speed = 0.0f;
    float   angle       = 0.0f;   // the largest one seen
};

ApplyNitro_t           o_apply_nitro = nullptr;
bool                   s_hooked      = false;
std::atomic<uintptr_t> s_player_car{0};
std::atomic<int32_t>   s_burn_level{kNoBurn};
std::atomic<bool>      s_drifting{false};
std::atomic<int64_t>   s_time_us{0};
DriftRun               s_drift;
Burn                   s_burn;
Spin                   s_spin;
double                 s_acceleration = 0.0;
float                  s_last_speed   = 0.0f;
float                  s_last_points  = 0.0f;

bool driving() {
    return features::speedrun::enabled &&
           (features::autopilot::enabled || features::farm::driving());
}

// A shockwave started in the air lands the car too fast for the AI to steer.
bool should_start(uintptr_t car, const game::car::Nitro& nitro) {
    if (nitro.points < nitro.max * kFull || s_drifting.load() || game::car::is_jumping(car) ||
        features::pickups::lining_up())
        return false;
    return features::nitro::enabled || s_acceleration > kStartAcceleration;
}

bool should_stop(const game::car::Nitro& nitro, int32_t active) {
    // What is picked up after a shockwave would burn away as plain nitro.
    if (nitro.points <= 0.0f || (s_burn.top_level == kShockwave && active < kShockwave))
        return true;
    return !features::nitro::enabled && s_burn.top_level < kShockwave &&
           s_burn.time_us >= kShortestBurnUs && s_acceleration < kStopAcceleration &&
           nitro.points < nitro.max * kNoLongerFull;
}

void measure_spin(uintptr_t car, float speed, float gained) {
    if (!s_spin.measuring) return;
    s_spin.lowest  = std::min(s_spin.lowest, speed);
    s_spin.gained += gained;
    s_spin.flags  |= game::car::motion_flags(car);
    if (s_spin.since_us < kSpinMeasuredUs) return;
    s_spin.measuring = false;
    if (features::drive_log::enabled)
        logger::write("[speedrun] spin: %.0f -> %.0f km/h (lowest %.0f), +%.1f points, "
                      "motion=%016llx\n", s_spin.start_speed * 3.6f, speed * 3.6f,
                      s_spin.lowest * 3.6f, s_spin.gained,
                      static_cast<unsigned long long>(s_spin.flags));
}

void try_spin(uintptr_t controller, uintptr_t car, const game::car::Nitro& nitro, float speed) {
    // On the ground a spin costs more speed than its nitro brings back.
    if (s_spin.since_us < kSpinPauseUs || nitro.firing || !game::car::is_jumping(car) ||
        nitro.points >= nitro.max * kSpinBelow || !game::car::spin(controller))
        return;
    s_spin             = {};
    s_spin.measuring   = true;
    s_spin.start_speed = speed;
    s_spin.lowest      = speed;
}

float length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

// Degrees between where the car is going and the road point the AI steers at, seen from above.
// A half turn when that point cannot be read, which leaves the drift to the AI.
float turn_ahead(uintptr_t driver, uintptr_t car) {
    Vec3 target{};
    if (!mem::safe_read(driver + offsets::AI_DRIVER_TARGET, &target, sizeof(target))) return 180.0f;
    const Vec3  position = game::car::position(car);
    const Vec3  velocity = game::car::velocity(car);
    const float x        = target.x - position.x;
    const float y        = target.y - position.y;
    return std::abs(std::atan2(velocity.x * y - velocity.y * x,
                               velocity.x * x + velocity.y * y)) * kDegrees;
}

void change_drift(Drift next, float angle, float speed) {
    const int64_t now = s_time_us.load();
    if (features::drive_log::enabled && s_drift.state != Drift::None)
        logger::write("[speedrun] drift %s: t=%.2f, %.2f s, %.0f -> %.0f km/h, turn up to %.0f deg\n",
                      s_drift.state == Drift::Allowed ? "allowed" : "blocked",
                      static_cast<double>(s_drift.since_us) / 1e6,
                      static_cast<double>(now - s_drift.since_us) / 1e6,
                      s_drift.start_speed * 3.6f, speed * 3.6f, s_drift.angle);
    s_drift = { next, now, speed, angle };
    s_drifting.store(next == Drift::Allowed);
}

void forget_drift() {
    s_drift = {};
    s_drifting.store(false);
}

void end_burn(float speed) {
    if (features::drive_log::enabled)
        logger::write("[speedrun] burn: asked for level %d, reached %d, %.2f s, %.0f -> %.0f km/h, "
                      "%.1f points\n", s_burn_level.load(), s_burn.top_level,
                      static_cast<double>(s_burn.time_us) / 1e6, s_burn.start_speed * 3.6f,
                      speed * 3.6f, s_burn.points_used);
    s_burn_level.store(kNoBurn);
}

void hk_apply_nitro(uintptr_t driver, const WantedLevel* wanted) {
    hookguard::Scope guard;
    const uintptr_t player = s_player_car.load();
    const uintptr_t car    = game::car::from_driver(driver);
    if (features::rivals::is_dumb(car)) {
        const WantedLevel none{};
        o_apply_nitro(driver, &none);
        return;
    }
    if (!driving() || !player || car != player) {
        const bool wait = player && car == player && features::pickups::lining_up() &&
                          !game::car::nitro(car).firing;
        const WantedLevel none{};
        o_apply_nitro(driver, wait ? &none : wanted);
        return;
    }
    const int32_t     level = s_burn_level.load();
    const WantedLevel chosen{ static_cast<uint8_t>(std::max(level, 0)), level != kNoBurn };
    o_apply_nitro(driver, &chosen);
}

} // namespace

void features::speedrun::install_hook(uintptr_t base) {
    s_hooked = hook::create("ai_apply_nitro", base, offsets::AI_APPLY_NITRO_RVA, hk_apply_nitro,
                            &o_apply_nitro);
}

bool features::speedrun::available() { return s_hooked; }

bool features::speedrun::filter_drift(uintptr_t driver, uintptr_t car, bool wanted) {
    const uintptr_t player = s_player_car.load();
    if (!player || car != player) return wanted;
    if (!driving()) {
        forget_drift();
        return wanted;
    }
    // The clock starts over with every race.
    if (s_drift.since_us > s_time_us.load()) forget_drift();
    const float angle = wanted ? turn_ahead(driver, car) : 0.0f;
    Drift next = Drift::None;
    // Two angles, so that the car does not twitch in and out of a drift.
    const float needed = s_drift.state == Drift::Allowed ? kDriftEndAngle : kDriftStartAngle;
    if (wanted) next = angle >= needed ? Drift::Allowed : Drift::Blocked;
    if (next != s_drift.state) change_drift(next, angle, length(game::car::velocity(car)));
    s_drift.angle = std::max(s_drift.angle, angle);
    return next == Drift::Allowed;
}

void features::speedrun::tick(uintptr_t controller, uintptr_t car, int64_t delta_us,
                              bool new_race) {
    s_player_car.store(car);
    const Vec3  v     = car ? game::car::velocity(car) : Vec3{};
    const float speed = length(v);
    if (new_race) {
        s_time_us.store(0);
        s_drifting.store(false);
    }
    if (delta_us > 0) s_time_us += delta_us;
    if (new_race || !car || !driving() || delta_us <= 0) {
        s_burn_level.store(kNoBurn);
        s_spin         = {};
        s_acceleration = 0.0;
        s_last_speed   = speed;
        return;
    }

    const double dt = static_cast<double>(delta_us) / 1e6;
    s_acceleration += ((speed - s_last_speed) / dt - s_acceleration) *
                      std::min(dt / kSmoothingSeconds, 1.0);
    s_last_speed = speed;

    const game::car::Nitro nitro = game::car::nitro(car);
    const float used   = std::max(s_last_points - nitro.points, 0.0f);
    const float gained = std::max(nitro.points - s_last_points, 0.0f);
    s_last_points = nitro.points;
    if (!(nitro.max > 0.0f)) return;

    s_spin.since_us += delta_us;
    measure_spin(car, speed, gained);

    if (s_burn_level.load() == kNoBurn) {
        if (!should_start(car, nitro)) {
            try_spin(controller, car, nitro, speed);
            return;
        }
        s_burn             = {};
        s_burn.start_speed = speed;
        s_burn_level.store(kShockwave);
        return;
    }
    s_burn.time_us     += delta_us;
    s_burn.points_used += used;
    const int32_t active = game::car::nitro_levels(car).active;
    s_burn.top_level     = std::max(s_burn.top_level, active);
    if (should_stop(nitro, active)) end_burn(speed);
}
