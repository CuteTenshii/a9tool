#include "reward_names.h"
#include "claim_request.h"
#include "../game/garage.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include <cstring>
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

// The message holds 191 characters; this leaves room for ", N more".
constexpr size_t kMaxListLength = 175;

std::string counted(const char* one, const char* many, int32_t amount) {
    return amount > 1 ? std::to_string(amount) + " " + many : one;
}

template<size_t N>
std::string counted(const RewardName (&names)[N], int32_t type, int32_t amount) {
    for (const RewardName& name : names)
        if (name.type == type) return counted(name.one, name.many, amount);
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

void features::reward_names::RewardList::add(const game::career::Reward& reward) {
    for (auto& known : rewards_) {
        if (known.type != reward.type || known.id != reward.id) continue;
        known.amount += reward.amount;
        return;
    }
    rewards_.push_back(reward);
}

void features::reward_names::RewardList::add(const char* one, const char* many, int32_t amount) {
    for (auto& known : named_) {
        if (strcmp(known.one, one) != 0) continue;
        known.amount += amount;
        return;
    }
    named_.push_back({ one, many, amount });
}

std::string features::reward_names::RewardList::text(void* provider) const {
    std::string list;
    int         more   = unknown_;
    const auto  append = [&](const std::string& text) {
        const std::string separator = list.empty() ? "" : ", ";
        if (text.empty() || list.size() + separator.size() + text.size() > kMaxListLength)
            ++more;
        else
            list += separator + text;
    };
    for (const auto& reward : rewards_) append(describe(provider, reward));
    for (const auto& named : named_) append(counted(named.one, named.many, named.amount));

    if (!more) return list;
    return list.empty() ? std::to_string(more) + (more > 1 ? " rewards" : " reward")
                        : list + ", " + std::to_string(more) + " more";
}
