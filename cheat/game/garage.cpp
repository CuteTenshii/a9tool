#include "garage.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include <cstddef>

namespace {

// Far above any real count; stops a walk over a vector that is not one.
constexpr ptrdiff_t kMaxCars = 4096;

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

game::garage::UpgradeState game::garage::next_upgrade(void* car, uint8_t stat, Upgrade& out) {
    struct Price {
        int32_t amount;
        int32_t currency;
        bool    present;
    };

    const uintptr_t base  = mem::module_base();
    void* const     stats = car_stats(car);
    if (!mem::has_vtable(stats, base + offsets::CAR_STATS_VTABLE_RVA))
        return UpgradeState::Unreadable;

    const uint64_t index    = stat;
    void*          upgraded = nullptr;
    mem::vcall<void*>(stats, offsets::CAR_STATS_VT_STAT, &upgraded, index);
    if (!mem::has_vtable(upgraded, base + offsets::CAR_STAT_VTABLE_RVA))
        return UpgradeState::Unreadable;

    out = {};
    mem::vcall<void*>(upgraded, offsets::CAR_STAT_VT_STAGE, &out.stage);
    if (!mem::vcall<bool>(stats, offsets::CAR_STATS_VT_CAN_UPGRADE, index))
        return UpgradeState::Unavailable;

    Price price{};
    mem::vcall<void*>(upgraded, offsets::CAR_STAT_VT_PRICE, &price, &out.stage);
    if (!price.present) return UpgradeState::Unavailable;
    out.price    = price.amount;
    out.currency = price.currency;
    return UpgradeState::Ready;
}
