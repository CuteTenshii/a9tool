#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"

bool  features::speedhack::enabled    = false;
float features::speedhack::multiplier = 2.0f;

namespace {

// The frame step hands its delta to physics, race logic and timers alike. Scaling
// further down, in Race::Update, leaves the physics running at normal speed.
using RaceStep_t = int64_t(*)(void* race_mode, int64_t* delta_us);

RaceStep_t o_race_step = nullptr;

int64_t scale_delta(int64_t dt) {
    using namespace features::speedhack;
    if (!enabled || dt <= 0 || dt > kMaxPlausibleDelta) return dt;

    float m = multiplier;
    if (m < MIN_MULTIPLIER) m = MIN_MULTIPLIER;
    if (m > MAX_MULTIPLIER) m = MAX_MULTIPLIER;

    const int64_t scaled = static_cast<int64_t>(static_cast<double>(dt) * m);
    return scaled > kMaxPlausibleDelta ? kMaxPlausibleDelta : scaled;
}

int64_t hk_race_step(void* race_mode, int64_t* delta_us) {
    hookguard::Scope guard;
    int64_t delta = scale_delta(*delta_us);

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[speedhack] first race step: %lld us, passed on as %lld us\n",
                      static_cast<long long>(*delta_us), static_cast<long long>(delta));
    }
    return o_race_step(race_mode, &delta);
}

} // namespace

void features::speedhack::install_hook(uintptr_t base) {
    hook::create("race_step", base, offsets::RACE_STEP_RVA, hk_race_step, &o_race_step);
}
