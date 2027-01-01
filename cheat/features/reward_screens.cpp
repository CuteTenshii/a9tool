#include "reward_screens.h"
#include "notify.h"
#include "reward_names.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <optional>
#include <string>
#include <vector>

bool features::reward_screens::skip_enabled = false;

namespace {

using ShowRewards_t = void*(*)(void* rewards, void* result, int32_t group);
using ShowTriumph_t = int64_t(*)(void* context, const uint16_t* reward);

ShowRewards_t o_show_rewards = nullptr;
ShowTriumph_t o_show_triumph = nullptr;
bool          s_hooked       = false;

// Far above any real count; stops a walk over a vector that is not one.
constexpr uintptr_t kMaxEntries = 256;
// The message holds 191 characters; this leaves room for ", N more".
constexpr size_t kMaxListLength = 175;

struct Received {
    std::vector<game::career::Reward> rewards;
    int                               unknown = 0;

    // Several packs often hold the same reward, so equal ones are added up.
    void add(const game::career::Reward& reward) {
        for (auto& known : rewards) {
            if (known.type != reward.type || known.id != reward.id) continue;
            known.amount += reward.amount;
            return;
        }
        rewards.push_back(reward);
    }
};

// The data as the kind of reward reward_names knows. Empty for the other types.
std::optional<game::career::Reward> read_reward(uint8_t type, uintptr_t data) {
    const auto id     = mem::read<int32_t>(data + offsets::NEW_REWARD_ID);
    const auto amount = mem::read<int32_t>(data + offsets::NEW_REWARD_AMOUNT);
    switch (type) {
    case offsets::NEW_REWARD_CARD_PACK:
        return game::career::Reward{ offsets::REWARD_CARD_PACK, id, 1 };
    case offsets::NEW_REWARD_BLUEPRINTS:
    case offsets::NEW_REWARD_BLUEPRINTS_FULL:
        return game::career::Reward{ offsets::REWARD_BLUEPRINTS, id, amount };
    case offsets::NEW_REWARD_IMPORT_PARTS:
    case offsets::NEW_REWARD_IMPORT_PARTS_FULL:
        return game::career::Reward{
            offsets::REWARD_IMPORT_PARTS, 0,
            mem::read<int32_t>(data + offsets::NEW_REWARD_PARTS_AMOUNT) };
    case offsets::NEW_REWARD_CURRENCY:
        return game::career::Reward{ offsets::REWARD_CURRENCY, id, amount };
    case offsets::NEW_REWARD_WILDCARDS:
    case offsets::NEW_REWARD_WILDCARDS_FULL:
        return game::career::Reward{ offsets::REWARD_WILDCARDS, 0, amount };
    default:
        return std::nullopt;
    }
}

// Pack items number their types differently but store the same data.
std::optional<game::career::Reward> read_pack_item(uint8_t type, uintptr_t data) {
    switch (type) {
    case offsets::PACK_ITEM_BLUEPRINTS:
    case offsets::PACK_ITEM_BLUEPRINTS_FULL:
        return read_reward(offsets::NEW_REWARD_BLUEPRINTS, data);
    case offsets::PACK_ITEM_WILDCARDS:
    case offsets::PACK_ITEM_WILDCARDS_FULL:
        return read_reward(offsets::NEW_REWARD_WILDCARDS, data);
    case offsets::PACK_ITEM_IMPORT_PARTS:
    case offsets::PACK_ITEM_IMPORT_PARTS_FULL:
        return read_reward(offsets::NEW_REWARD_IMPORT_PARTS, data);
    case offsets::PACK_ITEM_CURRENCY:
        return read_reward(offsets::NEW_REWARD_CURRENCY, data);
    default:
        return std::nullopt;
    }
}

bool read_range(uintptr_t vector, uintptr_t stride, uintptr_t (&range)[2]) {
    return mem::safe_read(vector, range, sizeof(range)) && range[0] && range[1] > range[0] &&
           range[1] - range[0] <= kMaxEntries * stride && (range[1] - range[0]) % stride == 0;
}

void log_data(const char* what, uint8_t type, uintptr_t data) {
    int32_t raw[4] = {};
    mem::safe_read(data, raw, sizeof(raw));
    logger::write("[reward screens] %s type=%d (%d %d %d %d)\n", what, type, raw[0], raw[1],
                  raw[2], raw[3]);
}

// False when the pack's contents are missing or unreadable.
bool add_pack_items(uintptr_t pack, Received& received) {
    uintptr_t range[2] = {};
    if (!read_range(pack + offsets::NEW_REWARD_PACK_ITEMS, offsets::PACK_ITEM_STRIDE, range))
        return false;
    for (uintptr_t item = range[0]; item < range[1]; item += offsets::PACK_ITEM_STRIDE) {
        uint8_t type = 0;
        if (!mem::safe_read(item + offsets::PACK_ITEM_TYPE, &type, sizeof(type))) return false;
        log_data("pack item", type, item);
        if (const auto reward = read_pack_item(type, item))
            received.add(*reward);
        else
            ++received.unknown;
    }
    return true;
}

void* provider_of(uintptr_t rewards) {
    const auto context  = mem::read<uintptr_t>(rewards + offsets::NEW_REWARDS_CONTEXT);
    void*      provider = nullptr;
    if (!context ||
        !mem::safe_read(context + offsets::CONTEXT_PROVIDER, &provider, sizeof(provider)) ||
        !mem::has_vtable(provider, mem::module_base() + offsets::PROVIDER_VTABLE_RVA))
        return nullptr;
    return provider;
}

// "5000 Credits, 3 Blueprints for ..., 2 more". Empty when the list could not be read.
std::string describe_group(uintptr_t rewards, int32_t group) {
    void* const provider = provider_of(rewards);
    uintptr_t   range[2] = {};
    if (!provider || group < 0 || group >= offsets::NEW_REWARDS_GROUP_COUNT ||
        !read_range(rewards + offsets::NEW_REWARDS_GROUPS +
                        group * offsets::NEW_REWARDS_GROUP_STRIDE,
                    offsets::NEW_REWARD_STRIDE, range))
        return {};

    Received received;
    for (uintptr_t entry = range[0]; entry < range[1]; entry += offsets::NEW_REWARD_STRIDE) {
        const auto type = mem::read<uint8_t>(entry + offsets::NEW_REWARD_TYPE);
        log_data("entry", type, entry);
        if (type == offsets::NEW_REWARD_CARD_PACK && add_pack_items(entry, received)) continue;
        if (const auto reward = read_reward(type, entry))
            received.add(*reward);
        else
            ++received.unknown;
    }

    std::string list;
    int         more = received.unknown;
    for (const auto& reward : received.rewards) {
        const std::string text      = features::reward_names::describe(provider, reward);
        const std::string separator = list.empty() ? "" : ", ";
        if (text.empty() || list.size() + separator.size() + text.size() > kMaxListLength) {
            ++more;
            continue;
        }
        list += separator + text;
    }
    if (!more) return list;
    return list.empty() ? std::to_string(more) + (more > 1 ? " rewards" : " reward")
                        : list + ", " + std::to_string(more) + " more";
}

// The result the game itself starts from before it opens the screen: closed, without an error.
void set_closed(void* result) {
    const auto address = reinterpret_cast<uintptr_t>(result);
    mem::write<uintptr_t>(address + offsets::SCREEN_RESULT_ANSWER, 0);
    mem::write<uint8_t>(address + offsets::SCREEN_RESULT_ANSWER_FLAG, 0);
    mem::write<uint8_t>(address + offsets::SCREEN_RESULT_CLOSED, 1);
    mem::write<uint8_t>(address + offsets::SCREEN_RESULT_FAILED, 0);
}

void* hk_show_rewards(void* rewards, void* result, int32_t group) {
    hookguard::Scope guard;
    if (!features::reward_screens::skip_enabled) return o_show_rewards(rewards, result, group);

    set_closed(result);
    logger::write("[reward screens] skipped the rewards of group %d\n", group);
    const std::string list = describe_group(reinterpret_cast<uintptr_t>(rewards), group);
    features::notify::push(features::notify::Kind::Info, "Rewards received",
                           list.empty() ? nullptr : list.c_str());
    return result;
}

int64_t hk_show_triumph(void* context, const uint16_t* reward) {
    hookguard::Scope guard;
    if (!features::reward_screens::skip_enabled) return o_show_triumph(context, reward);

    // The server has already granted the reward, and nothing reads what the screen returns.
    logger::write("[reward screens] skipped Triumph reward %d\n", reward[0]);
    features::notify::push(features::notify::Kind::Info, "Triumph reward received", nullptr);
    return 0;
}

} // namespace

void features::reward_screens::install_hook(uintptr_t base) {
    const bool rewards = hook::create("show_rewards", base, offsets::SHOW_REWARDS_RVA,
                                      hk_show_rewards, &o_show_rewards);
    const bool triumph = hook::create("show_triumph_reward", base,
                                      offsets::SHOW_TRIUMPH_REWARD_RVA, hk_show_triumph,
                                      &o_show_triumph);
    s_hooked = rewards && triumph;
}

bool features::reward_screens::available() { return s_hooked; }
