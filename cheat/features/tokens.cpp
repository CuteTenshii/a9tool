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

    // Present-thread pointer chain over game-owned objects: a hop onto a freed
    // page must fail the read, not fault the render thread.
    if (!mem::safe_read(base + offsets::TOKENS_APP_MGR_RVA,
                        &out.app_mgr, sizeof(out.app_mgr)) || !out.app_mgr)
        return false;
    if (!mem::safe_read(out.app_mgr + offsets::TOKENS_PROFILE_MGR_OFF,
                        &out.profile_mgr, sizeof(out.profile_mgr)) || !out.profile_mgr)
        return false;
    if (!mem::safe_read(out.profile_mgr + offsets::TOKENS_PROFILE_OBJ_OFF,
                        &out.profile_obj, sizeof(out.profile_obj)))
        return false;
    return out.profile_obj != 0;
}

void features::tokens::tick(uintptr_t base) {
    Chain c;
    if (!resolve(base, c)) return;
    // Probe the destination before writing: resolve proved the object chain,
    // but the page can still go away between the two calls.
    int32_t cur = 0;
    if (!mem::safe_read(c.profile_obj + offsets::TOKENS_FIELD_OFF, &cur, sizeof(cur))) return;
    mem::write<int32_t>(c.profile_obj + offsets::TOKENS_FIELD_OFF, fixed_value);
}
