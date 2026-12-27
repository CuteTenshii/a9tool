#include "special_event.h"
#include "../offsets.h"
#include "../utils/memory.h"

namespace {

constexpr game::solo_rewards::Layout kLayout {
    offsets::VAULT_HUB_CARDS,
    offsets::VAULT_CARD_GOAL,
    offsets::VAULT_GOAL_VT_LIMIT,
    offsets::VAULT_GOAL_VT_CLAIMED,
    offsets::VAULT_GOAL_VT_CONDITIONS,
};

struct OptionalPointer {
    const void* value;
    bool        present;
};

uintptr_t s_base = 0;

int32_t int_from(void* object, uintptr_t slot) {
    int32_t out = 0;
    mem::vcall<void*>(object, slot, &out);
    return out;
}

// Null when it could not be read.
void* stage_of(const void* hub) {
    if (!game::special_event::is_hub(hub)) return nullptr;
    void*     stage  = nullptr;
    uintptr_t vtable = 0;
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(hub) + offsets::VAULT_HUB_STAGE, &stage,
                        sizeof(stage)) ||
        !stage || !mem::safe_read(reinterpret_cast<uintptr_t>(stage), &vtable, sizeof(vtable)))
        return nullptr;
    for (const uintptr_t slot : { offsets::VAULT_STAGE_VT_ID, offsets::VAULT_STAGE_VT_COST,
                                  offsets::VAULT_STAGE_VT_CONDITIONS, offsets::VAULT_STAGE_VT_MET,
                                  offsets::VAULT_STAGE_VT_COMPLETED }) {
        uintptr_t getter = 0;
        if (!mem::safe_read(vtable + slot, &getter, sizeof(getter)) ||
            !mem::is_executable_address(s_base, getter))
            return nullptr;
    }
    return stage;
}

} // namespace

void game::special_event::init(uintptr_t base) { s_base = base; }

bool game::special_event::is_hub(const void* screen) {
    return s_base && mem::has_vtable(screen, s_base + offsets::VAULT_HUB_VTABLE_RVA);
}

bool game::special_event::stage(const void* hub, Stage& out) {
    void* const stage = stage_of(hub);
    if (!stage) return false;
    out = { int_from(stage, offsets::VAULT_STAGE_VT_ID),
            int_from(stage, offsets::VAULT_STAGE_VT_MET),
            int_from(stage, offsets::VAULT_STAGE_VT_CONDITIONS),
            mem::vcall<bool>(stage, offsets::VAULT_STAGE_VT_COMPLETED) };
    return true;
}

bool game::special_event::next_claims_autoplay(const void* hub) {
    return is_hub(hub) &&
           mem::read<int32_t>(reinterpret_cast<uintptr_t>(hub) + offsets::VAULT_HUB_NEXT_ACTION) ==
               offsets::VAULT_NEXT_CLAIMS_AUTOPLAY;
}

std::vector<void*> game::special_event::goals(const void* hub) {
    return is_hub(hub) ? solo_rewards::goals(s_base, hub, kLayout) : std::vector<void*>{};
}

game::special_event::Progress game::special_event::progress(void* goal) {
    return solo_rewards::progress(goal, kLayout);
}

const void* game::special_event::conditions(void* goal) {
    OptionalPointer conditions{};
    mem::vcall<void*>(goal, offsets::VAULT_GOAL_VT_CONDITIONS, &conditions);
    return conditions.present ? conditions.value : nullptr;
}

bool game::special_event::tickets(const void* hub, Tickets& out) {
    void* const stage = stage_of(hub);
    if (!stage) return false;
    const uintptr_t context =
        mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(hub) + offsets::SCREEN_CONTEXT);
    void* modes = nullptr;
    if (!mem::safe_read(context + offsets::CONTEXT_GAME_MODES, &modes, sizeof(modes)) ||
        !mem::has_vtable(modes, s_base + offsets::MODES_VTABLE_RVA))
        return false;

    void* vault = nullptr;
    mem::vcall<void*>(modes, offsets::MODES_VT_VAULT, &vault);
    if (!mem::has_vtable(vault, s_base + offsets::VAULT_VTABLE_RVA)) return false;

    const int32_t owned = int_from(vault, offsets::VAULT_VT_TICKETS);
    const int32_t cost  = int_from(stage, offsets::VAULT_STAGE_VT_COST);
    out = { static_cast<uint32_t>(owned), static_cast<uint32_t>(cost) };
    return owned >= 0 && cost >= 0;
}
