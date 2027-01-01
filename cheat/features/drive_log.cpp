#include "drive_log.h"
#include "autopilot.h"
#include "farm.h"
#include "nitro.h"
#include "speedhack.h"
#include "speedrun.h"
#include "../game/car.h"
#include "../game/race.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <algorithm>
#include <cmath>

bool features::drive_log::enabled = false;

namespace {

constexpr float   kMovingSpeed      = 2.0f;      // m/s: skips the countdown
constexpr int64_t kSampleIntervalUs = 1'000'000;

// In m/s: losing this much of the speed within the window takes a wall or another car.
constexpr float   kHitLoss         = 8.0f;
constexpr int64_t kHitWindowUs     = 100'000;
constexpr int64_t kHitPauseUs      = 500'000;

struct Run {
    uintptr_t car         = 0;
    bool      moving      = false;
    int64_t   time_us     = 0;
    int64_t   next_sample = 0;
    int64_t   firing_us   = 0;
    int64_t   full_us     = 0;   // nitro gained in this time is lost
    double    distance    = 0.0;
    float     top_speed   = 0.0f;
    uint32_t  nitro_state = 0;
    int32_t   hits         = 0;
    int32_t   wrecks       = 0;
    bool      wrecked      = false;
    bool      finished     = false;
    int64_t   longest_step = 0;
    int64_t   window_start = 0;      // of the speed the next hit is measured from
    float     window_speed = 0.0f;
};
Run       s_run;
uintptr_t s_base = 0;

double seconds(int64_t us) { return static_cast<double>(us) / 1e6; }

unsigned long long vtable_rva(uintptr_t field) {
    uintptr_t object = 0, vtable = 0;
    if (!mem::safe_read(field, &object, sizeof(object)) || !object ||
        !mem::safe_read(object, &vtable, sizeof(vtable)) || vtable < s_base)
        return 0;
    return vtable - s_base;
}

// Which classes drive the car, to find out where a speed limit could come from.
void log_drivers(uintptr_t controller) {
    const uintptr_t drivers = game::car::drivers(controller);
    if (!drivers) {
        logger::write("[drive] no drive controller\n");
        return;
    }
    logger::write("[drive] output=+0x%llx ai=+0x%llx manual=+0x%llx\n",
                  vtable_rva(drivers + offsets::DRIVERS_OUTPUT),
                  vtable_rva(drivers + offsets::DRIVERS_AI),
                  vtable_rva(drivers + offsets::DRIVERS_MANUAL));
}

void log_nitro_change(const game::car::NitroLevels& levels, const game::car::Nitro& nitro,
                      float speed) {
    logger::write("[drive] t=%.2f nitro %s: %.1f of %.1f, %.0f km/h, state=%08x allowed=%d "
                  "levels=%d%d%d\n", seconds(s_run.time_us), nitro.firing ? "on" : "off",
                  nitro.points, nitro.max, speed * 3.6f, levels.raw_state, levels.allowed,
                  levels.available[0], levels.available[1], levels.available[2]);
}

void log_sample(const game::car::NitroLevels& levels, const game::car::Nitro& nitro,
                const Vec3& pos, float speed) {
    logger::write("[drive] t=%.2f d=%.0f v=%.0f nitro=%.1f firing=%d levels=%d%d%d "
                  "safe=%.0f pos=%.0f %.0f %.0f\n", seconds(s_run.time_us), s_run.distance, speed * 3.6f,
                  nitro.points, nitro.firing, levels.available[0], levels.available[1],
                  levels.available[2], features::speedrun::safe_speed() * 3.6f, pos.x, pos.y,
                  pos.z);
}

// In meters, or -1 without other cars. Some positions are one step old, as this runs while
// the snapshots are being taken.
float nearest_car(const Vec3& pos) {
    float nearest = -1.0f;
    for (int i = 0; i < std::min(game::g_racer_count, static_cast<int>(game::MAX_RACERS)); ++i) {
        const game::RacerSnapshot& racer = game::g_racers[i];
        if (racer.isLocal) continue;
        const float meters = math::distance(racer.pos, pos);
        if (nearest < 0.0f || meters < nearest) nearest = meters;
    }
    return nearest;
}

// Landing after a jump takes speed away as well, so nothing counts until a moment after it.
void count_hits(uintptr_t car, const Vec3& velocity, bool firing) {
    const float speed   = std::hypot(velocity.x, velocity.y);
    const bool  wrecked = game::car::is_wrecked(car);
    if (wrecked && !s_run.wrecked) {
        ++s_run.wrecks;
        const Vec3 pos = game::car::position(car);
        logger::write("[drive] wreck: t=%.2f, %.0f km/h before, safe=%.0f, nitro=%d, "
                      "nearest car %.0f m, pos=%.0f %.0f %.0f\n", seconds(s_run.time_us),
                      s_run.window_speed * 3.6f, features::speedrun::safe_speed() * 3.6f, firing,
                      nearest_car(pos), pos.x, pos.y, pos.z);
    }
    // A respawned car starts at a speed of its own.
    if (wrecked || s_run.wrecked || game::car::is_jumping(car)) {
        s_run.window_start = s_run.time_us + kHitPauseUs;
        s_run.window_speed = speed;
        s_run.wrecked      = wrecked;
        return;
    }
    if (s_run.time_us < s_run.window_start) {
        s_run.window_speed = speed;
        return;
    }
    if (s_run.window_speed - speed >= kHitLoss) {
        ++s_run.hits;
        const Vec3 pos = game::car::position(car);
        logger::write("[drive] hit: t=%.2f, %.0f -> %.0f km/h, safe=%.0f, nitro=%d, "
                      "nearest car %.0f m, pos=%.0f %.0f %.0f\n", seconds(s_run.time_us),
                      s_run.window_speed * 3.6f, speed * 3.6f,
                      features::speedrun::safe_speed() * 3.6f, firing, nearest_car(pos), pos.x,
                      pos.y, pos.z);
        s_run.window_start = s_run.time_us + kHitPauseUs;
        s_run.window_speed = speed;
    } else if (speed > s_run.window_speed ||
               s_run.time_us - s_run.window_start >= kHitWindowUs) {
        s_run.window_start = s_run.time_us;
        s_run.window_speed = speed;
    }
}

void log_totals() {
    if (s_run.finished) return;
    s_run.finished = true;
    logger::write("[drive] %d hit(s) and %d wreck(s) in %.2f s and %.0f m, longest step %.1f ms\n",
                  s_run.hits, s_run.wrecks, seconds(s_run.time_us), s_run.distance,
                  static_cast<double>(s_run.longest_step) / 1000.0);
}

} // namespace

void features::drive_log::init(uintptr_t base) { s_base = base; }

void features::drive_log::tick(uintptr_t controller, uintptr_t car, int64_t delta_us,
                               bool new_race) {
    if (!enabled) {
        s_run = {};
        return;
    }
    if (new_race || car != s_run.car) {
        s_run     = {};
        s_run.car = car;
        logger::write("[drive] new run: auto-pilot=%d speedrun=%d infinite nitro=%d speed hack=%d (%.1fx)\n",
                      features::autopilot::enabled || features::farm::driving(),
                      features::speedrun::enabled, features::nitro::enabled,
                      features::speedhack::enabled,
                      features::speedhack::multiplier);
        log_drivers(controller);
    }

    const Vec3  v     = game::car::velocity(car);
    const float speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (!s_run.moving && speed < kMovingSpeed) return;
    s_run.moving = true;

    const game::car::Nitro       nitro  = game::car::nitro(car);
    const game::car::NitroLevels levels = game::car::nitro_levels(car);

    // Multiplayer races send no finish request. After them the position reads as zero.
    const Vec3 position = game::car::position(car);
    if (position.x == 0.0f && position.y == 0.0f && position.z == 0.0f) {
        log_totals();
        return;
    }

    s_run.time_us  += delta_us;
    s_run.distance += speed * seconds(delta_us);
    s_run.top_speed = std::max(s_run.top_speed, speed);
    if (nitro.firing) s_run.firing_us += delta_us;
    if (nitro.max > 0.0f && nitro.points >= nitro.max) s_run.full_us += delta_us;

    if (!s_run.finished) {
        s_run.longest_step = std::max(s_run.longest_step, delta_us);
        count_hits(car, v, nitro.firing);
    }

    if (levels.raw_state != s_run.nitro_state) {
        s_run.nitro_state = levels.raw_state;
        log_nitro_change(levels, nitro, speed);
    }
    if (s_run.time_us >= s_run.next_sample) {
        s_run.next_sample = s_run.time_us + kSampleIntervalUs;
        log_sample(levels, nitro, position, speed);
    }
}

void features::drive_log::race_finished(const uint8_t* stats) {
    if (!enabled) return;
    const auto time_stat = [stats](uint8_t id) {
        return seconds(mem::read<uint32_t>(reinterpret_cast<uintptr_t>(stats) +
                                           offsets::RACE_STAT_OFFSETS[id]));
    };
    logger::write("[drive] finished: time stats %.3f / %.3f / %.3f, clock=%.2f distance=%.0f "
                  "top=%.0f km/h nitro on=%.1f s, bar full=%.1f s\n",
                  time_stat(offsets::RACE_STAT_FIRST_TIME),
                  time_stat(offsets::RACE_STAT_FIRST_TIME + 1),
                  time_stat(offsets::RACE_STAT_LAST_TIME), seconds(s_run.time_us),
                  s_run.distance, s_run.top_speed * 3.6f, seconds(s_run.firing_us),
                  seconds(s_run.full_us));
    log_totals();
}
