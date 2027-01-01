#include "ads_block.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <atomic>

bool features::ads_block::ignore_enabled = false;

namespace {

using AllowanceCheck_t = bool(*)(void* allowance);

AllowanceCheck_t     o_active      = nullptr;
AllowanceCheck_t     o_needs_popup = nullptr;
bool                 s_hooked      = false;
std::atomic<int32_t> s_logged_state{-1};

// True when the free claims are only withheld because of the linked platform.
bool lifts_block(void* allowance) {
    if (!features::ads_block::ignore_enabled) return false;
    const auto state =
        mem::read<int32_t>(reinterpret_cast<uintptr_t>(allowance) + offsets::ALLOWANCE_STATE);
    if (state != offsets::ALLOWANCE_BLOCKED && state != offsets::ALLOWANCE_BLOCKED_HIDDEN)
        return false;
    if (s_logged_state.exchange(state) != state)
        logger::write("[ads] linked platform block ignored (state %d)\n", state);
    return true;
}

bool hk_active(void* allowance) {
    hookguard::Scope guard;
    return lifts_block(allowance) || o_active(allowance);
}

bool hk_needs_popup(void* allowance) {
    hookguard::Scope guard;
    return !lifts_block(allowance) && o_needs_popup(allowance);
}

} // namespace

void features::ads_block::install_hook(uintptr_t base) {
    const bool active = hook::create("allowance_active", base, offsets::ALLOWANCE_ACTIVE_RVA,
                                     hk_active, &o_active);
    const bool popup  = hook::create("allowance_needs_popup", base,
                                     offsets::ALLOWANCE_NEEDS_POPUP_RVA,
                                     hk_needs_popup, &o_needs_popup);
    s_hooked = active && popup;
}

bool features::ads_block::available() { return s_hooked; }
