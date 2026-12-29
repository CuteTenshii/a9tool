#include "features.h"
#include "best_time.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <windows.h>
#include <algorithm>
#include <chrono>

bool  features::speedhack::enabled    = false;
float features::speedhack::multiplier = 2.0f;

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
    if (!enabled || delta <= 0 || total <= delta) return o_race_step(race_mode, delta_us);
    return run_steps(race_mode, delta, total);
}

} // namespace

void features::speedhack::install_hook(uintptr_t base) {
    hook::create("race_step", base, offsets::RACE_STEP_RVA, hk_race_step, &o_race_step);
}
