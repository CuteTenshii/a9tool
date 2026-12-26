#include "features.h"
#include "../offsets.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <MinHook.h>
#include <windows.h>

bool    features::garage::enabled = false;
int32_t features::garage::level   = features::garage::MIN_LEVEL;

namespace {

using GetGarageLevel_t = uint16_t*(*)(void* profile, uint16_t* out);

GetGarageLevel_t o_get_garage_level = nullptr;
bool             s_hooked           = false;
volatile LONG    s_real_level       = -1;

uint16_t* hk_get_garage_level(void* profile, uint16_t* out) {
    hookguard::Scope guard;
    uint16_t* result = o_get_garage_level(profile, out);

    const LONG real = *result;
    if (InterlockedExchange(&s_real_level, real) != real)
        logger::write("[garage] real garage level = %ld\n", real);

    // Only the returned copy changes: the profile itself is serialised, and a
    // spoofed value stored there would outlive the checkbox.
    if (features::garage::enabled)
        *result = static_cast<uint16_t>(features::garage::level);
    return result;
}

} // namespace

void features::garage::clamp_level() {
    if (level < MIN_LEVEL) level = MIN_LEVEL;
    if (level > MAX_LEVEL) level = MAX_LEVEL;
}

void features::garage::install_hook(uintptr_t base) {
    if constexpr (offsets::GET_GARAGE_LEVEL_RVA == 0) {
        logger::write("[garage] getter unresolved for this build - spoof disabled\n");
        return;
    }

    const uintptr_t target = base + offsets::GET_GARAGE_LEVEL_RVA;
    if (!mem::is_executable_address(base, target)) {
        logger::write("[garage] getter target %p is not executable - not hooking\n",
                      reinterpret_cast<void*>(target));
        return;
    }

    MH_STATUS s = MH_CreateHook(reinterpret_cast<void*>(target),
                                reinterpret_cast<void*>(hk_get_garage_level),
                                reinterpret_cast<void**>(&o_get_garage_level));
    logger::write("[garage] MH_CreateHook garage_level=%d at %p\n",
                  s, reinterpret_cast<void*>(target));
    s_hooked = (s == MH_OK);
}

bool features::garage::available() { return s_hooked; }

int32_t features::garage::real_level() {
    return static_cast<int32_t>(InterlockedCompareExchange(&s_real_level, 0, 0));
}
