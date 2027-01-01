#include "multiplayer.h"
#include "ui.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include <cstdint>
#include <tuple>

namespace {

using GetDivision_t = void**(*)(void* series, void** out);

uintptr_t s_base = 0;

// Both count from the lowest one up.
struct Rank {
    uint8_t league;
    uint8_t division;
};

Rank rank_of(void* division) {
    Rank out{};
    return *mem::vcall<Rank*>(division, offsets::DIVISION_VT_RANK, &out);
}

// Calls the getter itself, because the rank spoof replaces its vtable entry.
void* current_division(void* series) {
    void* division = nullptr;
    reinterpret_cast<GetDivision_t>(s_base + offsets::SERIES_GET_DIVISION_RVA)(series, &division);
    if (!division)
        mem::vcall<void**>(series, offsets::SERIES_VT_FIRST_DIVISION, &division);
    return division;
}

} // namespace

void game::multiplayer::init(uintptr_t base) { s_base = base; }

bool game::multiplayer::car_locked(const void* car_list, void* car) {
    void* series = mem::read<void*>(reinterpret_cast<uintptr_t>(car_list) +
                                    offsets::MULTIPLAYER_CAR_LIST_SERIES);
    if (!mem::has_vtable(series, s_base + offsets::SERIES_VTABLE_RVA)) return false;
    void* const current = current_division(series);
    void*       needed  = nullptr;
    mem::vcall<void**>(series, offsets::SERIES_VT_CAR_DIVISION, &needed, car);
    if (!current || !needed) return false;
    const Rank mine = rank_of(current), least = rank_of(needed);
    return std::tie(mine.league, mine.division) < std::tie(least.league, least.division);
}

void* game::multiplayer::series_panel(const void* hub) {
    void* const container = mem::read<void*>(reinterpret_cast<uintptr_t>(hub) +
                                             offsets::MULTIPLAYER_HUB_CONTAINER);
    void* panel = nullptr;
    ui::find_child(container, [&panel](void* child) {
        panel = ui::as(child, offsets::SERIES_PANEL_TYPE_ID);
        return panel != nullptr;
    });
    return panel;
}
