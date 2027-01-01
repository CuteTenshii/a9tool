#include "rank_spoof.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>
#include <atomic>
#include <cstddef>

bool    features::rank_spoof::enabled  = false;
int32_t features::rank_spoof::league   = 0;
int32_t features::rank_spoof::division = 3;

namespace {

using features::rank_spoof::Rank;

// How the game returns the current league and division.
struct Indices {
    uint8_t league;
    uint8_t division;
    bool    present;
};

using GetObject_t  = void**(*)(void* event, void** out);
using GetIndices_t = Indices*(*)(void* event, Indices* out);

// Far above any real count; stops a read of something that is not a list of leagues.
constexpr ptrdiff_t kMaxLeagues = 32;

struct Slot {
    uintptr_t offset;
    uintptr_t getter;
    void*     hook;
    void**    entry;
};

GetObject_t       o_get_league   = nullptr;
GetObject_t       o_get_division = nullptr;
GetIndices_t      o_get_indices  = nullptr;
bool              s_installed    = false;
std::atomic<Rank> s_real{Rank{}};

int32_t division_count(void* league) {
    void* divisions = mem::vcall<void*>(league, offsets::LEAGUE_VT_DIVISIONS);
    return static_cast<int32_t>(mem::vcall<size_t>(divisions, offsets::DIVISIONS_VT_COUNT));
}

void remember_real(const Rank& rank) {
    const Rank last = s_real.exchange(rank);
    if (last.league == rank.league && last.division == rank.division) return;
    logger::write("[rank spoof] real rank: league %d, division %d\n", rank.league, rank.division);
}

struct Spoofed {
    void*   league = nullptr;  // null when the real rank has to be shown
    Indices indices{};
};

// The game sorts divisions from the lowest up, while players count them down to I.
Spoofed spoof(void* event) {
    Indices real{};
    o_get_indices(event, &real);
    const auto address = reinterpret_cast<uintptr_t>(event);
    void** const begin = mem::read<void**>(address + offsets::SERIES_LEAGUES);
    void** const end   = mem::read<void**>(address + offsets::SERIES_LEAGUES + sizeof(void*));
    const ptrdiff_t leagues = end - begin;
    if (!real.present || leagues <= 0 || leagues > kMaxLeagues || real.league >= leagues) return {};

    remember_real({ real.league, division_count(begin[real.league]) - real.division });
    if (!features::rank_spoof::enabled) return {};

    const int32_t index =
        std::clamp(features::rank_spoof::league, 0, static_cast<int32_t>(leagues) - 1);
    const int32_t divisions = division_count(begin[index]);
    if (divisions <= 0) return {};
    const int32_t division = std::clamp(divisions - features::rank_spoof::division, 0,
                                        divisions - 1);
    return { begin[index],
             { static_cast<uint8_t>(index), static_cast<uint8_t>(division), true } };
}

void** hk_get_league(void* event, void** out) {
    hookguard::Scope guard;
    const Spoofed shown = spoof(event);
    if (!shown.league) return o_get_league(event, out);
    *out = shown.league;
    return out;
}

void** hk_get_division(void* event, void** out) {
    hookguard::Scope guard;
    const Spoofed shown = spoof(event);
    if (!shown.league) return o_get_division(event, out);
    return mem::vcall<void**>(shown.league, offsets::LEAGUE_VT_DIVISION, out,
                              static_cast<int32_t>(shown.indices.division));
}

Indices* hk_get_indices(void* event, Indices* out) {
    hookguard::Scope guard;
    const Spoofed shown = spoof(event);
    if (!shown.league) return o_get_indices(event, out);
    *out = shown.indices;
    return out;
}

Slot s_slots[] = {
    { offsets::SERIES_VT_LEAGUE, offsets::SERIES_GET_LEAGUE_RVA,
      reinterpret_cast<void*>(hk_get_league), nullptr },
    { offsets::SERIES_VT_DIVISION, offsets::SERIES_GET_DIVISION_RVA,
      reinterpret_cast<void*>(hk_get_division), nullptr },
    { offsets::SERIES_VT_INDICES, offsets::SERIES_GET_INDICES_RVA,
      reinterpret_cast<void*>(hk_get_indices), nullptr },
};

bool recognised(uintptr_t base) {
    for (const Slot& slot : s_slots) {
        uintptr_t actual = 0;
        if (!mem::safe_read(base + offsets::SERIES_VTABLE_RVA + slot.offset, &actual,
                            sizeof(actual)) ||
            actual != base + slot.getter)
            return false;
    }
    return true;
}

} // namespace

void features::rank_spoof::install(uintptr_t base) {
    if (!recognised(base)) {
        logger::write("[rank spoof] series not recognised on this build, spoof disabled\n");
        return;
    }
    o_get_league   = reinterpret_cast<GetObject_t>(base + offsets::SERIES_GET_LEAGUE_RVA);
    o_get_division = reinterpret_cast<GetObject_t>(base + offsets::SERIES_GET_DIVISION_RVA);
    o_get_indices  = reinterpret_cast<GetIndices_t>(base + offsets::SERIES_GET_INDICES_RVA);
    s_installed    = true;
    for (Slot& slot : s_slots) {
        void** entry =
            reinterpret_cast<void**>(base + offsets::SERIES_VTABLE_RVA + slot.offset);
        if (!hook::replace_slot(entry, slot.hook)) {
            logger::write("[rank spoof] series vtable is not writable, spoof disabled\n");
            remove();
            return;
        }
        slot.entry = entry;
    }
    logger::write("[rank spoof] current rank getters replaced\n");
}

void features::rank_spoof::remove() {
    for (Slot& slot : s_slots) {
        if (!slot.entry) continue;
        const uintptr_t base =
            reinterpret_cast<uintptr_t>(slot.entry) - offsets::SERIES_VTABLE_RVA - slot.offset;
        if (!hook::replace_slot(slot.entry, reinterpret_cast<void*>(base + slot.getter)))
            logger::write("[rank spoof] WARNING: series vtable could not be restored\n");
        slot.entry = nullptr;
    }
    s_installed = false;
}

bool features::rank_spoof::available() { return s_installed; }

Rank features::rank_spoof::real() { return s_real.load(); }

void features::rank_spoof::clamp_rank() {
    league   = std::clamp(league, 0, LEAGUE_COUNT - 1);
    division = std::clamp(division, MIN_DIVISION, MAX_DIVISION);
}
