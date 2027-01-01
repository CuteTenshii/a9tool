#include "reward_names.h"
#include "claim_request.h"
#include "../game/garage.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include <vector>

namespace {

struct RewardName {
    int32_t     type;
    const char* one;
    const char* many;
};

constexpr RewardName kRewardNames[] = {
    { offsets::REWARD_BLUEPRINTS, "Blueprint", "Blueprints" },
    { offsets::REWARD_CAR_KEY, "Car Key", "Car Keys" },
    { offsets::REWARD_EMOJI, "Emoji", "Emojis" },
    { offsets::REWARD_IMPORT_PARTS, "Import Part", "Import Parts" },
    { offsets::REWARD_WILDCARDS, "Wildcard", "Wildcards" },
    { offsets::REWARD_OVERCLOCK_CHIPS, "Overclock Chip", "Overclock Chips" },
    { offsets::REWARD_CARD_PACK, "Card Pack", "Card Packs" },
    { offsets::REWARD_REPUTATION, "Reputation Point", "Reputation Points" },
    { offsets::REWARD_EPIC_WILDCARD, "Epic Wildcard", "Epic Wildcards" },
    { offsets::REWARD_ULTIMATE_STAR_UP, "Ultimate Star Up", "Ultimate Star Ups" },
};

constexpr RewardName kCurrencyNames[] = {
    { offsets::CURRENCY_CREDITS, "Credit", "Credits" },
    { offsets::CURRENCY_TOKENS, "Token", "Tokens" },
    { offsets::CURRENCY_STYLE_TOKENS, "Style Token", "Style Tokens" },
};

template<size_t N>
std::string counted(const RewardName (&names)[N], int32_t type, int32_t amount) {
    for (const RewardName& name : names)
        if (name.type == type)
            return amount > 1 ? std::to_string(amount) + " " + name.many : name.one;
    return {};
}

std::string car_name(void* provider, int32_t id) {
    std::vector<void*> cars;
    if (!game::garage::read_cars(provider, cars)) return {};
    for (void* car : cars)
        if (game::garage::car_id(car) == id) return game::text::car_name(car);
    return {};
}

std::string pack_name(void* provider, int32_t id) {
    void* packs = claim_request::get_object(provider, offsets::PROVIDER_VT_PACKS);
    void* pack  = nullptr;
    if (packs) mem::vcall<void>(packs, offsets::PACKS_VT_FIND, &pack, &id);
    if (!pack) return {};
    int32_t text_id = 0;
    return game::text::by_id(*mem::vcall<int32_t*>(pack, offsets::PACK_VT_NAME, &text_id));
}

} // namespace

std::string features::reward_names::describe(void* provider, const game::career::Reward& reward) {
    if (reward.type == offsets::REWARD_CURRENCY)
        return counted(kCurrencyNames, reward.id, reward.amount);

    std::string text = counted(kRewardNames, reward.type, reward.amount);
    if (reward.type == offsets::REWARD_CARD_PACK) {
        const std::string pack = pack_name(provider, reward.id);
        if (pack.empty()) return text;
        return reward.amount > 1 ? pack + " (x" + std::to_string(reward.amount) + ")" : pack;
    }
    if (reward.type == offsets::REWARD_BLUEPRINTS) {
        const std::string car = car_name(provider, reward.id);
        if (!car.empty()) text += " for " + car;
    }
    return text;
}
