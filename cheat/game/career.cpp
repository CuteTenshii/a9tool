#include "career.h"
#include "../offsets.h"
#include "../utils/memory.h"

namespace {

// Far above any real count; stops a walk over a vector that is not one.
constexpr ptrdiff_t kMaxItems = 512;

enum class Walk { Finished, Stopped, Unknown };

uintptr_t s_base = 0;

template<typename Visit>
Walk for_each(void* owner, uintptr_t vector_offset, uintptr_t item_vtable_rva, Visit visit) {
    void** range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(owner) + vector_offset, range, sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxItems)
        return Walk::Unknown;
    for (void** item = range[0]; item != range[1]; ++item) {
        if (!mem::has_vtable(*item, s_base + item_vtable_rva)) return Walk::Unknown;
        const Walk walk = visit(*item);
        if (walk != Walk::Finished) return walk;
    }
    return Walk::Finished;
}

} // namespace

void game::career::init(uintptr_t base) { s_base = base; }

bool game::career::for_each_event(void* game_modes, const std::function<bool(void*)>& visit) {
    if (!s_base || !mem::has_vtable(game_modes, s_base + offsets::MODES_VTABLE_RVA)) return false;

    void* career = nullptr;
    mem::vcall<void*>(game_modes, offsets::MODES_VT_CAREER, &career);
    if (!mem::has_vtable(career, s_base + offsets::CAREER_VTABLE_RVA)) return false;

    const Walk walk = for_each(
        career, offsets::CAREER_SEASONS, offsets::CAREER_SEASON_VTABLE_RVA, [&](void* season) {
            return for_each(season, offsets::CAREER_SEASON_EVENTS, offsets::CAREER_EVENT_VTABLE_RVA,
                            [&](void* event) {
                                return visit(event) ? Walk::Finished : Walk::Stopped;
                            });
        });
    return walk != Walk::Unknown;
}

bool game::career::map_reward(void* event, Reward& out) {
    const auto reward = mem::vcall<uintptr_t>(event, offsets::EVENT_VT_SATELLITE_REWARD);
    bool       present = false;
    return reward &&
           mem::safe_read(reward + offsets::REWARD_PRESENT, &present, sizeof(present)) && present &&
           mem::safe_read(reward + offsets::REWARD_TYPE, &out.type, sizeof(out.type)) &&
           mem::safe_read(reward + offsets::REWARD_ID, &out.id, sizeof(out.id)) &&
           mem::safe_read(reward + offsets::REWARD_AMOUNT, &out.amount, sizeof(out.amount));
}
