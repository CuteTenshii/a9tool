#include "features.h"
#include "../offsets.h"
#include "../utils/memory.h"

bool    features::tokens::enabled     = false;
int32_t features::tokens::fixed_value = 999999;

void features::tokens::tick(uintptr_t base) {
    uintptr_t app_mgr = mem::read<uintptr_t>(base + offsets::TOKENS_APP_MGR_RVA);
    if (!app_mgr) return;

    uintptr_t profile_mgr = mem::read<uintptr_t>(app_mgr + offsets::TOKENS_PROFILE_MGR_OFF);
    if (!profile_mgr) return;

    uintptr_t profile_obj = mem::read<uintptr_t>(profile_mgr + offsets::TOKENS_PROFILE_OBJ_OFF);
    if (!profile_obj) return;

    mem::write<int32_t>(profile_obj + offsets::TOKENS_FIELD_OFF, features::tokens::fixed_value);
}
