#include "multiplayer.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include <cstddef>
#include <cstdint>
#include <tuple>

namespace {

using GetDivision_t = void**(*)(void* series, void** out);

uintptr_t s_base = 0;

// The game builds its iterators in memory the caller provides.
class Iterator {
public:
    Iterator(void* range, uintptr_t getter) { mem::vcall<void>(range, getter, m_storage); }
    ~Iterator() {
        if (object()) mem::vcall<void*>(object(), offsets::ITERATOR_VT_DESTROY, 0);
    }
    Iterator(const Iterator&)            = delete;
    Iterator& operator=(const Iterator&) = delete;

    void* object() const { return *reinterpret_cast<void* const*>(m_storage); }

private:
    alignas(16) std::byte m_storage[offsets::ITERATOR_SIZE]{};
};

void* base_of(void* widget, uintptr_t entry) {
    const uintptr_t table = reinterpret_cast<uintptr_t>(widget) + offsets::WIDGET_BASES;
    return reinterpret_cast<void*>(table + mem::read<int32_t>(mem::read<uintptr_t>(table) + entry));
}

void* as_series_panel(void* widget) {
    const uint64_t type_id = offsets::SERIES_PANEL_TYPE_ID;
    return mem::vcall<void*>(base_of(widget, offsets::WIDGET_BASES_CAST), offsets::WIDGET_VT_CAST,
                             &type_id);
}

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
    void* container = mem::read<void*>(reinterpret_cast<uintptr_t>(hub) +
                                       offsets::MULTIPLAYER_HUB_CONTAINER);
    if (!container) return nullptr;
    void* children = mem::vcall<void*>(base_of(container, offsets::WIDGET_BASES_CONTAINER),
                                       offsets::CONTAINER_VT_CHILDREN);
    const Iterator end(children, offsets::RANGE_VT_END);
    const Iterator it(children, offsets::RANGE_VT_BEGIN);
    while (mem::vcall<bool>(it.object(), offsets::ITERATOR_VT_DIFFERS, end.object())) {
        void* child = nullptr;
        mem::vcall<void>(it.object(), offsets::ITERATOR_VT_GET, &child);
        void* const panel = child ? as_series_panel(child) : nullptr;
        if (panel) return panel;
        mem::vcall<void>(it.object(), offsets::ITERATOR_VT_NEXT);
    }
    return nullptr;
}
