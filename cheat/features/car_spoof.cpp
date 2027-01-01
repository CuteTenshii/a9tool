#include "car_spoof.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"

bool features::car_spoof::enabled = false;

namespace {

using IsOwned_t = bool(*)(void* car);

IsOwned_t         o_is_owned = nullptr;
hook::VtableEntry s_entry;

bool hk_is_owned(void* car) {
    hookguard::Scope guard;
    return features::car_spoof::enabled || o_is_owned(car);
}

} // namespace

void features::car_spoof::install(uintptr_t base) {
    const uintptr_t getter = base + offsets::LISTED_CAR_IS_OWNED_RVA;
    // Set first: the game may call the replaced entry at once.
    o_is_owned = reinterpret_cast<IsOwned_t>(getter);
    s_entry.replace("car ownership", base + offsets::LISTED_CAR_VTABLE_RVA + offsets::LISTED_CAR_VT_OWNED,
                    getter, reinterpret_cast<void*>(hk_is_owned));
}

void features::car_spoof::remove() { s_entry.restore(); }

bool features::car_spoof::available() { return s_entry.replaced(); }
