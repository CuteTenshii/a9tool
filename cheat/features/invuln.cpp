#include "invuln.h"
#include "pickups.h"
#include "route.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <atomic>

bool features::invuln::enabled = false;

namespace {

// (physics, state, flag): state 0 recovers the car, 1 to 3 wreck it. Every way of
// being wrecked ends here, and the game itself returns early for disabled states.
using SetWreckState_t = int64_t(*)(uintptr_t physics, int32_t state, uint8_t flag);

constexpr int32_t kFirstWreck = 1;
constexpr int32_t kLastWreck  = 3;

SetWreckState_t        o_set_wreck_state = nullptr;
std::atomic<uintptr_t> s_local_physics{0};

// The original clears the collected impact on every wreck; without that the same
// impact would ask for another wreck on each following step.
void clear_impact(uintptr_t physics) {
    const uintptr_t detector = mem::read<uintptr_t>(physics + offsets::PHYSICS_IMPACT);
    if (!detector) return;
    using Reset_t = void(*)(uintptr_t);
    mem::read<Reset_t>(mem::read<uintptr_t>(detector) + offsets::IMPACT_VT_RESET)(detector);
}

int64_t hk_set_wreck_state(uintptr_t physics, int32_t state, uint8_t flag) {
    hookguard::Scope guard;
    const bool local = physics == s_local_physics.load(std::memory_order_relaxed);
    const bool block = local && features::invuln::enabled &&
                       state >= kFirstWreck && state <= kLastWreck;

    static std::atomic<int> s_logged{0};
    if (local && s_logged.fetch_add(1, std::memory_order_relaxed) < 20)
        logger::write("[invuln] local car wreck state %d%s\n", state, block ? " blocked" : "");

    if (local && !block) {
        const bool wrecked = state >= kFirstWreck && state <= kLastWreck;
        if (wrecked) features::route::wrecked();
        features::pickups::set_wrecked(wrecked);
    }
    if (!block) return o_set_wreck_state(physics, state, flag);
    clear_impact(physics);
    return 0;
}

} // namespace

void features::invuln::set_local_physics(uintptr_t physics) {
    if (s_local_physics.exchange(physics, std::memory_order_relaxed) != physics)
        logger::write("[invuln] local car physics = %p\n", reinterpret_cast<void*>(physics));
}

void features::invuln::install_hook(uintptr_t base) {
    hook::create("set_wreck_state", base, offsets::SET_WRECK_STATE_RVA,
                 hk_set_wreck_state, &o_set_wreck_state);
}
