#include "ai_steering.h"
#include "car.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <cstddef>

namespace {

using game::ai_steering::Steering;

static_assert(offsetof(Steering, drift) == offsets::AI_STEERING_DRIFT);
static_assert(offsetof(Steering, value) == offsets::AI_STEERING_VALUE);

using Steer_t = Steering*(*)(uintptr_t driver, Steering* out, void* a3, void* a4);

Steer_t                     o_steer  = nullptr;
game::ai_steering::Adjust_t s_adjust = nullptr;
bool                        s_hooked = false;

Steering* hk_steer(uintptr_t driver, Steering* out, void* a3, void* a4) {
    hookguard::Scope guard;
    Steering* const steering = o_steer(driver, out, a3, a4);
    s_adjust(driver, game::car::from_driver(driver), *steering);
    return steering;
}

} // namespace

void game::ai_steering::install_hook(uintptr_t base, Adjust_t adjust) {
    s_adjust = adjust;
    s_hooked = hook::create("ai_steer", base, offsets::AI_STEER_RVA, hk_steer, &o_steer);
}

bool game::ai_steering::available() { return s_hooked; }
