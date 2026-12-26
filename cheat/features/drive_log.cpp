#include "features.h"
#include "../game/car.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <algorithm>
#include <cmath>

bool features::drive_log::enabled = false;

namespace {

constexpr float   kMovingSpeed      = 2.0f;      // m/s: skips the countdown
constexpr int64_t kSampleIntervalUs = 1'000'000;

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
                  "pos=%.0f %.0f %.0f\n", seconds(s_run.time_us), s_run.distance, speed * 3.6f,
                  nitro.points, nitro.firing, levels.available[0], levels.available[1],
                  levels.available[2], pos.x, pos.y, pos.z);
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

    s_run.time_us  += delta_us;
    s_run.distance += speed * seconds(delta_us);
    s_run.top_speed = std::max(s_run.top_speed, speed);
    if (nitro.firing) s_run.firing_us += delta_us;
    if (nitro.max > 0.0f && nitro.points >= nitro.max) s_run.full_us += delta_us;

    if (levels.raw_state != s_run.nitro_state) {
        s_run.nitro_state = levels.raw_state;
        log_nitro_change(levels, nitro, speed);
    }
    if (s_run.time_us >= s_run.next_sample) {
        s_run.next_sample = s_run.time_us + kSampleIntervalUs;
        log_sample(levels, nitro, game::car::position(car), speed);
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
}
