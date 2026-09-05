#include "features.h"
#include "../offsets.h"
#include "../game/build_guard.h"
#include "../utils/memory.h"

bool    features::tokens::enabled     = false;
int32_t features::tokens::fixed_value = 999999;

bool features::tokens::resolve(uintptr_t base, Chain& out) {
    out = Chain{};
    if (!base) return false;

    // The AppManager global has not been re-derived for this build; without it
    // the chain would start from base+0, which is the PE header.
    if constexpr (offsets::TOKENS_APP_MGR_RVA == 0) return false;

    // This runs from the Present hook, not from the race hooks, so it needs its
    // own check: on a mismatched build the RVA points at unrelated data and the
    // write at the end of the chain lands somewhere arbitrary.
    if (!game::g_build_ok) return false;

    out.app_mgr = mem::read<uintptr_t>(base + offsets::TOKENS_APP_MGR_RVA);
    if (!out.app_mgr) return false;

    out.profile_mgr = mem::read<uintptr_t>(out.app_mgr + offsets::TOKENS_PROFILE_MGR_OFF);
    if (!out.profile_mgr) return false;

    out.profile_obj = mem::read<uintptr_t>(out.profile_mgr + offsets::TOKENS_PROFILE_OBJ_OFF);
    return out.profile_obj != 0;
}

void features::tokens::tick(uintptr_t base) {
    Chain c;
    if (!resolve(base, c)) return;
    mem::write<int32_t>(c.profile_obj + offsets::TOKENS_FIELD_OFF, fixed_value);
}
