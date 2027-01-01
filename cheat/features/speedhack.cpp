#include "speedhack.h"
#include "best_time.h"
#include "replay.h"
#include "../game/car.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

bool  features::speedhack::enabled             = false;
float features::speedhack::multiplier          = 2.0f;
bool  features::speedhack::velocity_enabled    = false;
float features::speedhack::velocity_multiplier = 2.0f;

namespace {

using Clock = std::chrono::steady_clock;

// The frame step drives physics, AI, race logic and timers alike. Going further down, to
// Race::Update, leaves the physics running at normal speed.
using RaceStep_t = int64_t(*)(void* race_mode, int64_t* delta_us);

// Past this the frame gives up the rest of its steps: slower than asked beats frozen.
constexpr auto kFrameBudget = std::chrono::milliseconds(25);

// The AI steers once per step: any longer and it reacts too late at speed.
constexpr int64_t kLongestStepUs = 1'000'000 / 30;

constexpr ULONGLONG kReportEveryMs = 5000;

// About a sixteenth of normal speed at 60 fps.
constexpr int64_t kPendingRestartStepUs = 1000;

RaceStep_t o_race_step = nullptr;

// What the speed hack asked for and what fitted in the budget, since the last report.
struct Totals {
    int64_t         game_us  = 0;
    int64_t         asked_us = 0;
    int64_t         run_us   = 0;
    int             frames   = 0;
    int             steps    = 0;
    Clock::duration spent{};
};

Totals    s_totals;
ULONGLONG s_reported_at = 0;

void report() {
    const ULONGLONG now = GetTickCount64();
    if (now - s_reported_at < kReportEveryMs) return;
    // Frames from before a pause or a menu say nothing about this race.
    if (s_reported_at && now - s_reported_at < 2 * kReportEveryMs && s_totals.game_us > 0) {
        const auto   spent_us = std::chrono::duration_cast<std::chrono::microseconds>(s_totals.spent);
        const double game_us  = static_cast<double>(s_totals.game_us);
        logger::write("[speedhack] asked for %.1fx, ran %.1fx: %.1f steps and %.1f ms per frame\n",
                      static_cast<double>(s_totals.asked_us) / game_us,
                      static_cast<double>(s_totals.run_us) / game_us,
                      static_cast<double>(s_totals.steps) / s_totals.frames,
                      static_cast<double>(spent_us.count()) / 1000.0 / s_totals.frames);
    }
    s_totals      = {};
    s_reported_at = now;
}

// The AI decides once per step, so one long step would leave it steering too rarely.
int64_t run_steps(void* race_mode, int64_t delta_us, int64_t total_us) {
    const Clock::time_point start = Clock::now();
    // All of the same length, because the rest could be too short for the physics.
    const int64_t longest = std::min(delta_us, kLongestStepUs);
    const int64_t count   = (total_us + longest - 1) / longest;
    const int64_t length  = (total_us + count - 1) / count;

    int64_t result    = 0;
    int64_t remaining = total_us;
    do {
        int64_t step = std::min(length, remaining);
        remaining -= step;
        ++s_totals.steps;
        result = o_race_step(race_mode, &step);
    } while (remaining > 0 && Clock::now() - start < kFrameBudget &&
             !features::best_time::restart_pending());

    ++s_totals.frames;
    s_totals.game_us  += delta_us;
    s_totals.asked_us += total_us;
    s_totals.run_us   += total_us - remaining;
    s_totals.spent    += Clock::now() - start;
    report();
    return result;
}

int64_t hk_race_step(void* race_mode, int64_t* delta_us) {
    hookguard::Scope guard;
    using namespace features::speedhack;
    const int64_t delta = *delta_us;
    if (delta > kPendingRestartStepUs && features::best_time::restart_pending()) {
        int64_t step = kPendingRestartStepUs;
        return o_race_step(race_mode, &step);
    }
    if (features::replay::playing()) {
        const float replay_speed = features::replay::next_step_speed();
        int64_t     total = static_cast<int64_t>(static_cast<double>(delta) * replay_speed);
        if (replay_speed <= 0.0f) return 0;
        return total > delta ? run_steps(race_mode, delta, total) : o_race_step(race_mode, &total);
    }

    const double  speed = std::clamp(multiplier, MIN_MULTIPLIER, MAX_MULTIPLIER);
    const int64_t total = static_cast<int64_t>(static_cast<double>(delta) * speed);
    return (enabled && delta > 0 && total > delta)
               ? run_steps(race_mode, delta, total)
               : o_race_step(race_mode, delta_us);
}

struct SpeedLimit {
    float   metres_per_second;
    uint8_t present;
};

using SpeedLimit_t  = SpeedLimit*(*)(uintptr_t physics, SpeedLimit* out);
using SpeedAssist_t = void(*)(uintptr_t physics, const float* seconds);

// Added per unit of multiplier above 1, about what the car itself does from a standstill.
constexpr float kExtraAcceleration = 12.0f;

// Below this the direction of the velocity is mostly noise.
constexpr float kSlowestPush = 5.0f;

constexpr ULONGLONG kCarReportEveryMs = 2000;

SpeedLimit_t  o_speed_limit  = nullptr;
SpeedAssist_t o_speed_assist = nullptr;

std::atomic<uintptr_t> s_local_physics{0};
std::atomic<bool>      s_in_the_air{false};

float car_factor(uintptr_t physics) {
    using namespace features::speedhack;
    if (!velocity_enabled || !physics ||
        physics != s_local_physics.load(std::memory_order_relaxed))
        return 1.0f;
    return std::clamp(velocity_multiplier, MIN_MULTIPLIER, MAX_MULTIPLIER);
}

SpeedLimit* hk_speed_limit(uintptr_t physics, SpeedLimit* out) {
    hookguard::Scope guard;
    SpeedLimit* const limit = o_speed_limit(physics, out);
    if (limit->present) limit->metres_per_second *= car_factor(physics);
    return limit;
}

void report_car(float speed, float limit, float factor, float throttle) {
    static ULONGLONG s_last = 0;
    const ULONGLONG  now    = GetTickCount64();
    if (now - s_last < kCarReportEveryMs) return;
    s_last = now;
    logger::write("[speedhack] car only x%.1f: %.0f km/h, limit %.0f km/h, throttle %.2f\n",
                  factor, speed * 3.6f, limit * 3.6f, throttle);
}

// The engine alone may never reach the raised limit.
void push(uintptr_t physics, float seconds, float factor) {
    void* const body = mem::read<void*>(physics + offsets::PHYSICS_BODY);
    if (!body || !std::isfinite(seconds) || seconds <= 0.0f) return;

    Vec3 velocity{};
    mem::vcall<Vec3*>(body, offsets::BODY_VT_GET_VELOCITY, &velocity);
    const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y +
                                  velocity.z * velocity.z);
    SpeedLimit limit{};
    hk_speed_limit(physics, &limit);
    if (!limit.present || !std::isfinite(speed)) return;

    const float throttle = mem::read<float>(physics + offsets::PHYSICS_THROTTLE);
    report_car(speed, limit.metres_per_second, factor, throttle);
    if (throttle < 0.0f || speed < kSlowestPush || speed >= limit.metres_per_second ||
        s_in_the_air.load(std::memory_order_relaxed) ||
        mem::read<int32_t>(physics + offsets::PHYSICS_WRECK_STATE) != 0)
        return;

    const float faster = std::min(speed + (factor - 1.0f) * kExtraAcceleration * seconds,
                                  limit.metres_per_second);
    const float scale  = faster / speed;
    const Vec3  pushed{ velocity.x * scale, velocity.y * scale, velocity.z * scale };
    mem::vcall<void>(body, offsets::BODY_VT_SET_VELOCITY, &pushed);
}

void hk_speed_assist(uintptr_t physics, const float* seconds) {
    hookguard::Scope guard;
    o_speed_assist(physics, seconds);
    const float factor = car_factor(physics);
    if (factor > 1.0f) push(physics, *seconds, factor);
}

} // namespace

void features::speedhack::set_local_car(uintptr_t car, uintptr_t physics) {
    s_in_the_air.store(car && game::car::is_jumping(car), std::memory_order_relaxed);
    s_local_physics.store(car ? physics : 0, std::memory_order_relaxed);
}

void features::speedhack::install_hook(uintptr_t base) {
    hook::create("race_step", base, offsets::RACE_STEP_RVA, hk_race_step, &o_race_step);
    // Without the raised limit the push would only be scaled back.
    if (hook::create("speed_limit", base, offsets::PHYSICS_SPEED_LIMIT_RVA, hk_speed_limit,
                     &o_speed_limit))
        hook::create("speed_assist", base, offsets::PHYSICS_SPEED_ASSIST_RVA, hk_speed_assist,
                     &o_speed_assist);
}
