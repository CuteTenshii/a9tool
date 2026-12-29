#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"

bool features::car_spoof::enabled = false;

namespace {

using IsOwned_t = bool(*)(void* car);

IsOwned_t o_is_owned = nullptr;
void**    s_slot     = nullptr;

bool hk_is_owned(void* car) {
    hookguard::Scope guard;
    return features::car_spoof::enabled || o_is_owned(car);
}

} // namespace

void features::car_spoof::install(uintptr_t base) {
    const uintptr_t slot   = base + offsets::LISTED_CAR_VTABLE_RVA + offsets::LISTED_CAR_VT_OWNED;
    const uintptr_t getter = base + offsets::LISTED_CAR_IS_OWNED_RVA;
    uintptr_t       actual = 0;
    if (!mem::safe_read(slot, &actual, sizeof(actual)) || actual != getter) {
        logger::write("[car spoof] car not recognised on this build, spoof disabled\n");
        return;
    }
    o_is_owned = reinterpret_cast<IsOwned_t>(getter);
    s_slot     = reinterpret_cast<void**>(slot);
    if (!hook::replace_slot(s_slot, reinterpret_cast<void*>(hk_is_owned))) {
        logger::write("[car spoof] car vtable is not writable, spoof disabled\n");
        s_slot = nullptr;
        return;
    }
    logger::write("[car spoof] car ownership check replaced\n");
}

void features::car_spoof::remove() {
    if (!s_slot) return;
    if (!hook::replace_slot(s_slot, reinterpret_cast<void*>(o_is_owned)))
        logger::write("[car spoof] WARNING: car vtable could not be restored\n");
    s_slot = nullptr;
}

bool features::car_spoof::available() { return s_slot != nullptr; }
