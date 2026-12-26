#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"

#ifdef _MSC_VER
#include <intrin.h>
#define CALLER_ADDRESS() _ReturnAddress()
#else
#define CALLER_ADDRESS() __builtin_return_address(0)
#endif

bool features::underpowered::ignore_enabled = false;

namespace {

using WarningActive_t = bool(*)(void* config);

WarningActive_t o_warning_active = nullptr;
uintptr_t       s_base           = 0;
bool            s_hooked         = false;

bool from_start_race(uintptr_t caller) {
    return caller >= s_base + offsets::START_CAREER_RACE_RVA &&
           caller <  s_base + offsets::START_CAREER_RACE_END_RVA;
}

bool hk_warning_active(void* config) {
    const auto caller = reinterpret_cast<uintptr_t>(CALLER_ADDRESS());
    hookguard::Scope guard;
    // Another reader scales a value with this setting, so only the START button is answered.
    if (!features::underpowered::ignore_enabled || !from_start_race(caller))
        return o_warning_active(config);

    logger::write("[underpowered] warning skipped, starting the race\n");
    return false;
}

} // namespace

void features::underpowered::install_hook(uintptr_t base) {
    s_base   = base;
    s_hooked = hook::create("underpowered_warning_active", base,
                            offsets::UNDERPOWERED_WARNING_ACTIVE_RVA,
                            hk_warning_active, &o_warning_active);
}

bool features::underpowered::available() { return s_hooked; }
