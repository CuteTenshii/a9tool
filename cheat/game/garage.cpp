#include "garage.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include <algorithm>
#include <cstddef>

namespace {

// Far above any real count; stops a walk over a vector that is not one.
constexpr ptrdiff_t kMaxCars = 4096;

constexpr uint64_t kStatCount = 4;

struct Price {
    int32_t amount;
    int32_t currency;
    bool    present;
};

constexpr uintptr_t kCarLists[] = {
    offsets::CAR_LIST_VTABLE_RVA,
    offsets::EVENT_CAR_LIST_VTABLE_RVA,
    offsets::ACTIVATION_CAR_LIST_VTABLE_RVA,
    offsets::VAULT_CAR_LIST_VTABLE_RVA,
    offsets::MULTIPLAYER_CAR_LIST_VTABLE_RVA,
};
constexpr uintptr_t kCarPages[] = {
    offsets::CAR_SELECTION_VTABLE_RVA,
    offsets::EVENT_CAR_SELECTION_VTABLE_RVA,
    offsets::VAULT_CAR_SELECTION_VTABLE_RVA,
    offsets::MULTIPLAYER_CAR_SELECTION_VTABLE_RVA,
};

template<size_t N>
bool is_any_of(void* screen, const uintptr_t (&vtables)[N]) {
    return std::any_of(std::begin(vtables), std::end(vtables), [&](uintptr_t rva) {
        return mem::has_vtable(screen, mem::module_base() + rva);
    });
}

// The cars of a car list, or the one a car's page is about.
std::vector<void*> cars_on(void* screen) {
    const auto address = reinterpret_cast<uintptr_t>(screen);
    if (is_any_of(screen, kCarPages)) {
        void* car = nullptr;
        if (!mem::safe_read(address + offsets::CAR_SELECTION_CAR, &car, sizeof(car)) || !car)
            return {};
        return { car };
    }
    if (!is_any_of(screen, kCarLists)) return {};

    static_assert(offsets::CAR_LIST_CARS_END == offsets::CAR_LIST_CARS_BEGIN + sizeof(void*));
    void** range[2] = {};
    if (!mem::safe_read(address + offsets::CAR_LIST_CARS_BEGIN, range, sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxCars)
        return {};
    return { range[0], range[1] };
}

bool can_upgrade_any(void* stats) {
    for (uint64_t stat = 0; stat < kStatCount; ++stat)
        if (mem::vcall<bool>(stats, offsets::CAR_STATS_VT_CAN_UPGRADE, stat)) return true;
    return false;
}

// Null unless the car's stats are laid out as expected.
void* upgraded_stat(void* stats, uint64_t stat) {
    const uintptr_t base = mem::module_base();
    if (!mem::has_vtable(stats, base + offsets::CAR_STATS_VTABLE_RVA)) return nullptr;
    void* upgraded = nullptr;
    mem::vcall<void*>(stats, offsets::CAR_STATS_VT_STAT, &upgraded, stat);
    return mem::has_vtable(upgraded, base + offsets::CAR_STAT_VTABLE_RVA) ? upgraded : nullptr;
}

int32_t count_parts(void* upgraded, uintptr_t slot, uint64_t rarity) {
    int32_t count = 0;
    mem::vcall<void*>(upgraded, slot, &count, rarity);
    return count;
}

} // namespace

bool game::garage::read_cars(void* provider, std::vector<void*>& cars) {
    void* garage = nullptr;
    mem::vcall<void*>(provider, offsets::PROVIDER_VT_WALLETS, &garage);
    void** range[2] = {};
    if (!mem::has_vtable(garage, mem::module_base() + offsets::GARAGE_VTABLE_RVA) ||
        !mem::safe_read(reinterpret_cast<uintptr_t>(garage) + offsets::GARAGE_CARS, range,
                        sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxCars)
        return false;
    cars.assign(range[0], range[1]);
    return true;
}

bool game::garage::is_owned(void* car) {
    const uintptr_t base = mem::module_base();
    if (!mem::has_vtable(car, base + offsets::LISTED_CAR_VTABLE_RVA))
        return mem::vcall<bool>(car, offsets::LISTED_CAR_VT_OWNED);
    return reinterpret_cast<bool(*)(void*)>(base + offsets::LISTED_CAR_IS_OWNED_RVA)(car);
}

int32_t game::garage::car_id(void* car) {
    int32_t id = 0;
    return *mem::vcall<int32_t*>(car, offsets::LISTED_CAR_VT_ID, &id);
}

void* game::garage::car_stats(void* car) {
    void* stats = nullptr;
    mem::vcall<void*>(car, offsets::LISTED_CAR_VT_STATS, &stats);
    return stats;
}

int32_t game::garage::blueprints(void* stats) {
    int32_t owned = 0;
    mem::vcall<void*>(stats, offsets::CAR_STATS_VT_BLUEPRINTS, &owned);
    return owned;
}

bool game::garage::is_part_ready(void* car) {
    return mem::vcall<bool>(car, offsets::LISTED_CAR_VT_PART_READY);
}

std::optional<game::garage::AssemblyProgress> game::garage::assembly_progress(void* car) {
    struct Found {
        uintptr_t entry;
        bool      present;
    };
    using FindProfileCar_t = Found*(*)(void* profile, Found* out, const int32_t* car_id);

    const uintptr_t base = mem::module_base();
    if (!mem::has_vtable(car, base + offsets::LISTED_CAR_VTABLE_RVA)) return std::nullopt;
    void* const profile =
        mem::read<void*>(reinterpret_cast<uintptr_t>(car) + offsets::LISTED_CAR_PROFILE);
    if (!profile) return std::nullopt;

    const int32_t id = car_id(car);
    Found         found{};
    reinterpret_cast<FindProfileCar_t>(base + offsets::FIND_PROFILE_CAR_RVA)(profile, &found, &id);
    if (!found.present) return std::nullopt;
    return AssemblyProgress{ mem::read<int32_t>(found.entry + offsets::PROFILE_CAR_BLUEPRINTS),
                             mem::read<int32_t>(found.entry + offsets::PROFILE_CAR_ASSEMBLED) };
}

uint8_t game::garage::car_class(void* car) {
    return mem::vcall<uint8_t>(car, offsets::LISTED_CAR_VT_CLASS);
}

int32_t game::garage::stars(void* stats) {
    uint8_t tier[24] = {};
    mem::vcall<void*>(stats, offsets::CAR_STATS_VT_STAR_UP_TIER, tier);
    return tier[0];
}

int32_t game::garage::rank(void* stats) {
    uint16_t rank = 0;
    return *mem::vcall<uint16_t*>(stats, offsets::CAR_STATS_VT_RANK, &rank);
}

game::garage::UpgradeState game::garage::next_upgrade(void* car, uint8_t stat, Upgrade& out,
                                                 std::optional<uint8_t> lent_stage_limit) {
    const uint64_t index    = stat;
    void* const    stats    = car_stats(car);
    void* const    upgraded = upgraded_stat(stats, index);
    if (!upgraded) return UpgradeState::Unreadable;

    out = {};
    mem::vcall<void*>(upgraded, offsets::CAR_STAT_VT_STAGE, &out.stage);
    const bool allowed = lent_stage_limit
                             ? out.stage < *lent_stage_limit
                             : mem::vcall<bool>(stats, offsets::CAR_STATS_VT_CAN_UPGRADE, index);
    if (!allowed) return UpgradeState::Unavailable;

    Price price{};
    mem::vcall<void*>(upgraded, offsets::CAR_STAT_VT_PRICE, &price, &out.stage);
    if (!price.present) return UpgradeState::Unavailable;
    out.price    = price.amount;
    out.currency = price.currency;
    return UpgradeState::Ready;
}

game::garage::PartState game::garage::next_part(void* car, uint8_t stat, uint8_t rarity, Part& out) {
    void* const upgraded = upgraded_stat(car_stats(car), stat);
    if (!upgraded) return PartState::Unreadable;

    const uint64_t kind = rarity;
    out         = {};
    out.rarity  = rarity;
    out.applied = count_parts(upgraded, offsets::CAR_STAT_VT_PARTS_APPLIED, kind);
    if (count_parts(upgraded, offsets::CAR_STAT_VT_FREE_PART_SLOTS, kind) <= 0)
        return PartState::NoSlot;
    if (count_parts(upgraded, offsets::CAR_STAT_VT_PARTS_OWNED, kind) <= 0)
        return PartState::NoPart;

    Price price{};
    if (!mem::vcall<bool>(upgraded, offsets::CAR_STAT_VT_CAN_APPLY_PART, kind) ||
        !mem::vcall<bool>(upgraded, offsets::CAR_STAT_VT_NEXT_PART_SLOT, kind, &out.tier, &out.id))
        return PartState::NoSlot;
    mem::vcall<void*>(upgraded, offsets::CAR_STAT_VT_PART_PRICE, &price, kind);
    if (!price.present) return PartState::Unreadable;
    out.price    = price.amount;
    out.currency = price.currency;
    return PartState::Ready;
}

std::vector<game::garage::LentCar> game::garage::read_lent_cars(void* screen) {
    std::vector<LentCar> lent;
    const uintptr_t      base = mem::module_base();
    for (void* const car : cars_on(screen)) {
        if (!mem::has_vtable(car, base + offsets::EVENT_CAR_VTABLE_RVA) ||
            !mem::vcall<bool>(car, offsets::LISTED_CAR_VT_FREE_TRY))
            continue;
        void* const stats = car_stats(car);
        if (!mem::has_vtable(stats, base + offsets::EVENT_CAR_STATS_VTABLE_RVA) ||
            !can_upgrade_any(stats))
            continue;
        uint8_t limit = 0;
        mem::vcall<void*>(stats, offsets::CAR_STATS_VT_STAGE_LIMIT, &limit);
        lent.push_back({ car_id(car), limit });
    }
    return lent;
}
