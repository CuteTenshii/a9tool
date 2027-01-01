#include "hints.h"
#include "farm.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"

bool features::hints::skip_enabled = false;

namespace {

using MayStart_t = bool(*)(void* car_selection);
using HasHint_t  = bool(*)(void* settings);

MayStart_t o_may_start    = nullptr;
HasHint_t  o_breakthrough = nullptr;
HasHint_t  o_money_run    = nullptr;
bool       s_hooked       = false;

// The farm would stop at an explanation, as at any screen it does not know.
bool skipping() { return features::hints::skip_enabled || features::farm::enabled(); }

bool hk_may_start(void* car_selection) {
    hookguard::Scope guard;
    if (!skipping()) return o_may_start(car_selection);
    logger::write("[hints] starting the race without its explanation\n");
    return true;
}

bool hk_breakthrough(void* settings) {
    hookguard::Scope guard;
    return !skipping() && o_breakthrough(settings);
}

bool hk_money_run(void* settings) {
    hookguard::Scope guard;
    return !skipping() && o_money_run(settings);
}

} // namespace

void features::hints::install_hook(uintptr_t base) {
    s_hooked = hook::create("hint_may_start", base, offsets::HINT_MAY_START_RVA, hk_may_start,
                            &o_may_start);
    hook::create("hint_breakthrough", base, offsets::HINT_BREAKTHROUGH_ACTIVE_RVA, hk_breakthrough,
                 &o_breakthrough);
    hook::create("hint_money_run", base, offsets::HINT_MONEY_RUN_ACTIVE_RVA, hk_money_run,
                 &o_money_run);
}

bool features::hints::available() { return s_hooked; }
