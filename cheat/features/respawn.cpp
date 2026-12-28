#include "features.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"

bool features::respawn::instant_enabled = false;

namespace {

uintptr_t s_base = 0;

// The racer's respawn manager, or null when it is not of a known class.
void* manager_of(uintptr_t racer) {
    uintptr_t manager = 0, vtable = 0, update = 0;
    if (!mem::safe_read(racer + offsets::RACER_PB, &manager, sizeof(manager)) || !manager ||
        !mem::safe_read(manager, &vtable, sizeof(vtable)) ||
        !mem::safe_read(vtable + offsets::RESPAWN_VT_UPDATE, &update, sizeof(update)) ||
        update != s_base + offsets::RESPAWN_UPDATE_RVA)
        return nullptr;
    return reinterpret_cast<void*>(manager);
}

// The conditions the manager checks itself once its delay has passed.
bool may_respawn(void* manager) {
    const uintptr_t address = reinterpret_cast<uintptr_t>(manager);
    return mem::read<int32_t>(address + offsets::RESPAWN_MODE) == 0 &&
           mem::read<uint8_t>(address + offsets::RESPAWN_ALLOWED) != 0;
}

} // namespace

void features::respawn::init(uintptr_t base) { s_base = base; }

void features::respawn::tick(uintptr_t racer, uintptr_t car) {
    static bool s_reported = false;
    if (!instant_enabled ||
        !mem::vcall<bool>(reinterpret_cast<void*>(car), offsets::CAR_VT_WRECKED)) {
        s_reported = false;
        return;
    }

    void* const manager = manager_of(racer);
    const bool  allowed = manager && may_respawn(manager);
    if (!s_reported) {
        s_reported = true;
        logger::write("[respawn] wrecked, manager %p, %s\n", manager,
                      allowed ? "respawning now" : "left to the game");
    }
    // Repeated until the car has recovered, as the game does: a respawn is only queued here.
    if (allowed)
        mem::vcall<void>(manager, offsets::RESPAWN_VT_RESPAWN, offsets::RESPAWN_REASON_WRECK);
}
