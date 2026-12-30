#include "features.h"
#include "claim_request.h"
#include "../game/career.h"
#include "../game/garage.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <map>
#include <string>
#include <vector>

bool features::map_rewards::enabled = false;

namespace {

using namespace claim_request;
using mem::vcall;

constexpr ULONGLONG kRetryAfterMs = 10 * 60 * 1000;

struct Ready {
    int32_t              event;
    bool                 known;
    game::career::Reward reward;
};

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

using ClaimSatellite_t = int64_t(*)(void* service, const int32_t* id, void* callback);

uintptr_t s_base = 0;

Request  s_request("Career map reward", features::claims::claim_ready);
Callback s_callback(&s_request);

std::vector<Ready>           s_ready;
std::map<int32_t, ULONGLONG> s_retry_at;

void log_once(bool& logged, const char* what) {
    if (!logged) logger::write("[map] %s not recognised, map rewards skipped\n", what);
    logged = true;
}

bool collect_event(void* event, int& total) {
    if (!vcall<bool>(event, offsets::EVENT_VT_HAS_SATELLITE)) return true;
    ++total;
    if (!vcall<bool>(event, offsets::EVENT_VT_SATELLITE_CLAIMABLE)) return true;
    Ready ready{};
    vcall<void*>(event, offsets::EVENT_VT_ID, &ready.event);
    ready.known = game::career::map_reward(event, ready.reward);
    s_ready.push_back(ready);
    return true;
}

void log_state(int total) {
    static int s_last_total = -1;
    static int s_last_ready = -1;
    const int  ready        = static_cast<int>(s_ready.size());
    if (total == s_last_total && ready == s_last_ready) return;
    s_last_total = total;
    s_last_ready = ready;
    logger::write("[map] career map rewards: %d in total, %d to claim\n", total, ready);
}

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
    void* packs = get_object(provider, offsets::PROVIDER_VT_PACKS);
    void* pack  = nullptr;
    if (packs) vcall<void>(packs, offsets::PACKS_VT_FIND, &pack, &id);
    if (!pack) return {};
    int32_t text_id = 0;
    return game::text::by_id(*vcall<int32_t*>(pack, offsets::PACK_VT_NAME, &text_id));
}

// Falls back to the event for rewards whose type is not known.
std::string describe(void* provider, const Ready& ready) {
    std::string text;
    if (ready.known && ready.reward.type == offsets::REWARD_CURRENCY)
        text = counted(kCurrencyNames, ready.reward.id, ready.reward.amount);
    else if (ready.known)
        text = counted(kRewardNames, ready.reward.type, ready.reward.amount);
    if (text.empty()) return "After career event " + std::to_string(ready.event);

    if (ready.reward.type == offsets::REWARD_CARD_PACK) {
        const std::string pack = pack_name(provider, ready.reward.id);
        if (pack.empty()) return text;
        return ready.reward.amount > 1 ? pack + " (x" + std::to_string(ready.reward.amount) + ")"
                                       : pack;
    }
    if (ready.reward.type == offsets::REWARD_BLUEPRINTS) {
        const std::string car = car_name(provider, ready.reward.id);
        if (!car.empty()) text += " for " + car;
    }
    return text;
}

void* career_service(void* provider) {
    void* service = get_object(services_of(provider), offsets::SERVICES_VT_CAREER);
    if (service && mem::read<uintptr_t>(mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(service)) +
                                        offsets::CAREER_SERVICE_VT_CLAIM_SATELLITE) ==
                       s_base + offsets::CLAIM_SATELLITE_REWARD_RVA)
        return service;

    static bool s_logged = false;
    log_once(s_logged, "claim service");
    return nullptr;
}

} // namespace

void features::map_rewards::init(uintptr_t base) {
    if (!offsets::CLAIM_SATELLITE_REWARD_RVA ||
        !mem::is_executable_address(base, base + offsets::CLAIM_SATELLITE_REWARD_RVA)) {
        logger::write("[map] no usable claim function on this build\n");
        return;
    }
    s_base = base;
}

void features::map_rewards::collect(void* game_modes) {
    s_ready.clear();
    if (!s_base || !enabled) return;

    int         total    = 0;
    static bool s_logged = false;
    if (!game::career::for_each_event(game_modes,
                                      [&](void* event) { return collect_event(event, total); })) {
        s_ready.clear();
        log_once(s_logged, "career event list");
        return;
    }
    log_state(total);
}

void features::map_rewards::claim_ready(void* provider) {
    if (!s_base || !enabled) return;

    const ULONGLONG now = GetTickCount64();
    while (!s_ready.empty() && now < s_retry_at[s_ready.back().event]) s_ready.pop_back();
    if (s_ready.empty()) return;

    void* service = career_service(provider);
    if (!service) return;
    const Ready       next = s_ready.back();
    const std::string text = describe(provider, next);
    if (!s_request.begin(static_cast<uint32_t>(next.event), text)) return;

    s_ready.pop_back();
    s_retry_at[next.event] = now + kRetryAfterMs;
    logger::write("[map] claiming career map reward %d: %s (known=%d type=%d id=%d amount=%d)\n",
                  next.event, text.c_str(), next.known, next.reward.type, next.reward.id,
                  next.reward.amount);
    CallbackRef callback{ &s_callback, {} };
    reinterpret_cast<ClaimSatellite_t>(s_base + offsets::CLAIM_SATELLITE_REWARD_RVA)(
        service, &next.event, &callback);
}

bool features::map_rewards::available() { return s_base != 0 && features::claims::available(); }
