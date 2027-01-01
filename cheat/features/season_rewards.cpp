#include "season_rewards.h"
#include "reward_names.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <optional>

namespace {

using features::reward_names::RewardList;

// Far above any real count; stops a walk over a vector that is not one.
constexpr uintptr_t kMaxTiers   = 1024;
constexpr uintptr_t kMaxRewards = 64;

std::optional<uint8_t> shared_type(uint8_t type) {
    switch (type) {
    case offsets::TIER_REWARD_BLUEPRINTS:       return offsets::REWARD_BLUEPRINTS;
    case offsets::TIER_REWARD_CAR_KEY:          return offsets::REWARD_CAR_KEY;
    case offsets::TIER_REWARD_CURRENCY:         return offsets::REWARD_CURRENCY;
    case offsets::TIER_REWARD_EMOJI:            return offsets::REWARD_EMOJI;
    case offsets::TIER_REWARD_IMPORT_PARTS:     return offsets::REWARD_IMPORT_PARTS;
    case offsets::TIER_REWARD_WILDCARDS:        return offsets::REWARD_WILDCARDS;
    case offsets::TIER_REWARD_OVERCLOCK_CHIPS:  return offsets::REWARD_OVERCLOCK_CHIPS;
    case offsets::TIER_REWARD_CARD_PACK:        return offsets::REWARD_CARD_PACK;
    case offsets::TIER_REWARD_EPIC_WILDCARD:    return offsets::REWARD_EPIC_WILDCARD;
    case offsets::TIER_REWARD_ULTIMATE_STAR_UP: return offsets::REWARD_ULTIMATE_STAR_UP;
    default:                                    return std::nullopt;
    }
}

// The other types keep something else in the id's place, which would stop equal ones adding up.
bool has_id(uint8_t type) {
    return type == offsets::TIER_REWARD_BLUEPRINTS || type == offsets::TIER_REWARD_CURRENCY ||
           type == offsets::TIER_REWARD_CARD_PACK;
}

bool add_reward(uintptr_t reward, uintptr_t tier, RewardList& list) {
    uint8_t type   = 0;
    int32_t id     = 0;
    int32_t amount = 0;
    if (!mem::safe_read(reward + offsets::TIER_REWARD_TYPE, &type, sizeof(type)) ||
        !mem::safe_read(reward + offsets::TIER_REWARD_ID, &id, sizeof(id)) ||
        !mem::safe_read(reward + offsets::TIER_REWARD_AMOUNT, &amount, sizeof(amount)))
        return false;
    logger::write("[season] reward of tier index %d: type=%d id=%d amount=%d\n",
                  static_cast<int>(tier), type, id, amount);

    if (const auto shared = shared_type(type))
        list.add({ *shared, has_id(type) ? id : 0, amount });
    else if (type == offsets::TIER_REWARD_DECAL)
        list.add("Decal", "Decals", amount);
    else if (type == offsets::TIER_REWARD_VIP_POINTS)
        list.add("VIP Point", "VIP Points", amount);
    else
        list.add_unknown();
    return true;
}

bool add_track(uintptr_t track, uintptr_t tier, RewardList& list) {
    uint8_t   state   = 0;
    uintptr_t rewards = 0;
    mem::Range range{};
    if (!mem::has_vtable(reinterpret_cast<void*>(track),
                         mem::module_base() + offsets::TRACK_VTABLE_RVA) ||
        !mem::safe_read(track + offsets::TRACK_STATE, &state, sizeof(state)))
        return false;
    if (state != offsets::TRACK_CLAIMABLE && state != offsets::TRACK_CLAIMABLE_OTHER) return true;

    if (!mem::safe_read(track + offsets::TRACK_REWARDS, &rewards, sizeof(rewards)) || !rewards ||
        !mem::read_range(rewards, offsets::TIER_REWARD_STRIDE, kMaxRewards, range))
        return false;
    for (uintptr_t at = range.begin; at < range.end; at += offsets::TIER_REWARD_STRIDE)
        if (!add_reward(at, tier, list)) return false;
    return true;
}

bool add_tiers(uintptr_t season, RewardList& list) {
    mem::Range tiers{};
    if (!mem::read_range(season + offsets::SEASON_TIERS, sizeof(uintptr_t), kMaxTiers, tiers))
        return false;
    for (uintptr_t at = tiers.begin; at < tiers.end; at += sizeof(uintptr_t)) {
        uintptr_t tier = 0;
        if (!mem::safe_read(at, &tier, sizeof(tier)) ||
            !mem::has_vtable(reinterpret_cast<void*>(tier),
                             mem::module_base() + offsets::TIER_VTABLE_RVA))
            return false;
        for (const uintptr_t offset : offsets::TIER_TRACKS) {
            uintptr_t track = 0;
            if (!mem::safe_read(tier + offset, &track, sizeof(track)) ||
                !add_track(track, (at - tiers.begin) / sizeof(uintptr_t), list))
                return false;
        }
    }
    return true;
}

} // namespace

std::string features::season_rewards::pending_rewards(void* provider, void* season) {
    RewardList list;
    if (!add_tiers(reinterpret_cast<uintptr_t>(season), list)) {
        logger::write("[season] tiers not recognised, the rewards are not listed\n");
        return {};
    }
    return list.text(provider);
}
