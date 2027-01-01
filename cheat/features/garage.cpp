#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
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
    s_hooked = hook::create("garage_level", base, offsets::GET_GARAGE_LEVEL_RVA,
                            hk_get_garage_level, &o_get_garage_level);
}

bool features::garage::available() { return s_hooked; }

int32_t features::garage::real_level() {
    return static_cast<int32_t>(InterlockedCompareExchange(&s_real_level, 0, 0));
}
