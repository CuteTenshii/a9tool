#include "claims.h"
#include "auto_upgrade.h"
#include "car_assembly.h"
#include "car_unlock.h"
#include "claim_request.h"
#include "collector.h"
#include "goals.h"
#include "map_rewards.h"
#include "packs.h"
#include "season.h"
#include "star_up.h"
#include "../game/daily_event.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <vector>

bool features::claims::enabled = false;

namespace {

constexpr int32_t kDailyClaimable   = 2;
constexpr int32_t kComboClaimable   = 1;
constexpr int32_t kMissionClaimable = 1;
constexpr int8_t  kMissionSlots     = 32;
constexpr size_t  kMaxDailyTasks    = 32;

struct ByteList {
    const uint8_t* begin;
    const uint8_t* end;
    const uint8_t* capacity;
};

using UpdateBadge_t      = int64_t(*)(uint8_t* menu);
using DestroyProvider_t  = void(*)(void* provider);
using ClaimDaily_t       = int64_t(*)(void* service, const ByteList* ids, uint8_t with_combo, void* callback);
using ClaimAllMissions_t = int64_t(*)(void* service, void* callback);

UpdateBadge_t      o_update_badge       = nullptr;
DestroyProvider_t  o_destroy_provider   = nullptr;
ClaimDaily_t       s_claim_daily        = nullptr;
ClaimAllMissions_t s_claim_all_missions = nullptr;
bool               s_hooked             = false;
uintptr_t          s_base               = 0;

std::atomic<void*> s_provider{nullptr};
std::atomic<void*> s_game_modes{nullptr};
bool               s_ads_offered = true;

using namespace claim_request;
using mem::vcall;

// Extra arguments follow the out pointer, as in the game's own getters.
void* mission_in_slot(void* missions, int8_t slot) {
    void* out = nullptr;
    vcall<void*>(missions, offsets::MISSIONS_VT_SLOT, &out, slot);
    return out;
}

Request s_daily("Daily goals", features::claims::claim_ready);
Request s_missions("Challenges", features::claims::claim_ready);

Callback s_daily_callback(&s_daily);
Callback s_missions_callback(&s_missions);

void claim_daily_goals(void* provider) {
    void* model = get_object(provider, offsets::PROVIDER_VT_DAILY);

    void** range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(model) + offsets::DAILY_TASKS, range, sizeof(range)) ||
        range[1] < range[0] || static_cast<size_t>(range[1] - range[0]) > kMaxDailyTasks)
        return;

    std::vector<uint8_t> ids;
    for (void** task = range[0]; task != range[1]; ++task)
        if (vcall<int32_t>(*task, offsets::DAILY_TASK_VT_STATE) == kDailyClaimable)
            ids.push_back(vcall<uint8_t>(*task, offsets::DAILY_TASK_VT_ID));

    // Same choice as the game's own buttons: without the "claim all" perk, the combo
    // goes alone and goals go one at a time.
    const bool combo = vcall<int32_t>(model, offsets::DAILY_VT_COMBO_STATE) == kComboClaimable;
    if (!vcall<bool>(model, offsets::DAILY_VT_CAN_CLAIM_ALL)) {
        if (combo) ids.clear();
        else if (ids.size() > 1) ids.resize(1);
    }
    if (ids.empty() && !combo) return;

    uint64_t key = combo ? 1ULL << 63 : 0;
    char     line[128] = {};
    int      used      = 0;
    for (const uint8_t id : ids) {
        key |= 1ULL << (id % 63);
        used += snprintf(line + used, sizeof(line) - used, " %d", id);
    }
    if (!s_daily.begin(key)) return;

    logger::write("[claims] claiming daily goals:%s%s\n", line, combo ? " + goal combo" : "");
    const ByteList list{ ids.data(), ids.data() + ids.size(), ids.data() + ids.size() };
    CallbackRef    callback{ &s_daily_callback, {} };
    s_claim_daily(get_object(services_of(provider), offsets::SERVICES_VT_DAILY), &list, combo, &callback);
}

void claim_missions(void* provider) {
    void*    model = get_object(provider, offsets::PROVIDER_VT_PROFILE);
    uint64_t ready = 0;
    for (int8_t slot = 0; slot < kMissionSlots; ++slot) {
        void* mission = mission_in_slot(model, slot);
        if (mission && vcall<int32_t>(mission, offsets::MISSION_VT_STATE) == kMissionClaimable)
            ready |= 1ULL << slot;
    }
    if (!ready || !s_missions.begin(ready)) return;

    logger::write("[claims] claiming challenges, slots 0x%llx\n", static_cast<unsigned long long>(ready));
    CallbackRef callback{ &s_missions_callback, {} };
    s_claim_all_missions(get_object(services_of(provider), offsets::SERVICES_VT_MISSIONS), &callback);
}

bool is_provider(const void* object) {
    uintptr_t vtable = 0;
    const bool known = mem::safe_read(reinterpret_cast<uintptr_t>(object), &vtable, sizeof(vtable)) &&
                       vtable == s_base + offsets::PROVIDER_VTABLE_RVA;

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[claims] data provider %p %s\n", object, known ? "found" : "not recognised");
    }
    return known;
}

// Null when the menu's context is not laid out as expected.
void* context_member(const uint8_t* menu, void* provider, uintptr_t offset) {
    const uintptr_t context = mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(menu) + offsets::MENU_CONTEXT);
    void* context_provider  = nullptr;
    void* member            = nullptr;
    if (mem::safe_read(context + offsets::CONTEXT_PROVIDER, &context_provider, sizeof(void*)) &&
        mem::safe_read(context + offset, &member, sizeof(void*)) &&
        context_provider == provider && member)
        return member;

    static bool s_logged = false;
    if (!s_logged)
        logger::write("[claims] main menu context not recognised, ads, map rewards and career races skipped\n");
    s_logged = true;
    return nullptr;
}

// Whether the game would show an ad rather than hand over an ad reward for free. An
// unknown layout counts as yes, which leaves those rewards alone.
bool ads_offered(const uint8_t* menu, void* provider) {
    void* ads = context_member(menu, provider, offsets::CONTEXT_ADS);
    return !ads || vcall<bool>(ads, offsets::ADS_VT_AVAILABLE);
}

int64_t hk_update_badge(uint8_t* menu) {
    hookguard::Scope guard;
    const int64_t result = o_update_badge(menu);
    void* provider = mem::read<void*>(reinterpret_cast<uintptr_t>(menu) + offsets::MENU_PROVIDER);
    s_provider     = is_provider(provider) ? provider : nullptr;
    if (s_provider.load()) {
        s_ads_offered = ads_offered(menu, provider);
        void* game_modes = context_member(menu, provider, offsets::CONTEXT_GAME_MODES);
        features::goals::set_game_modes(game_modes);
        s_game_modes = game_modes;
        if (game_modes) features::map_rewards::collect(game_modes);
    }
    features::claims::claim_ready();
    return result;
}

void hk_destroy_provider(void* provider) {
    hookguard::Scope guard;
    void* expected = provider;
    if (s_provider.compare_exchange_strong(expected, nullptr)) {
        features::goals::set_game_modes(nullptr);
        s_game_modes = nullptr;
    }
    o_destroy_provider(provider);
}

} // namespace

void features::claims::install_hook(uintptr_t base) {
    if (!mem::is_executable_address(base, base + offsets::CLAIM_DAILY_TASKS_RVA) ||
        !mem::is_executable_address(base, base + offsets::CLAIM_ALL_MISSIONS_RVA)) {
        logger::write("[claims] no usable claim functions on this build\n");
        return;
    }
    s_base               = base;
    s_claim_daily        = reinterpret_cast<ClaimDaily_t>(base + offsets::CLAIM_DAILY_TASKS_RVA);
    s_claim_all_missions = reinterpret_cast<ClaimAllMissions_t>(base + offsets::CLAIM_ALL_MISSIONS_RVA);

    // Without the destructor hook the saved provider could dangle, so it comes first.
    s_hooked = hook::create("destroy_provider", base, offsets::DESTROY_PROVIDER_RVA,
                            hk_destroy_provider, &o_destroy_provider) &&
               hook::create("update_badge", base, offsets::UPDATE_REWARD_BADGE_RVA,
                            hk_update_badge, &o_update_badge);
}

void features::claims::claim_ready() {
    void* provider = s_provider.load();
    if (!provider) return;
    if (enabled) {
        claim_daily_goals(provider);
        claim_missions(provider);
    }
    features::packs::claim_ready(provider, s_ads_offered);
    features::season::claim_ready(provider);
    features::map_rewards::claim_ready(provider);
    features::collector::claim_ready(provider, s_game_modes.load());
    features::car_unlock::claim_ready(provider);
    features::car_assembly::claim_ready(provider);
    features::star_up::claim_ready(provider);
    features::auto_upgrade::claim_ready(provider);
}

void features::claims::screen_shown(void* screen) {
    features::map_rewards::screen_shown(screen);
    if (!s_hooked || !game::daily_event::is_activation_page(screen)) return;

    const uintptr_t context =
        mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(screen) + offsets::SCREEN_CONTEXT);
    void* provider   = nullptr;
    void* game_modes = nullptr;
    if (!mem::safe_read(context + offsets::CONTEXT_PROVIDER, &provider, sizeof(provider)) ||
        !mem::safe_read(context + offsets::CONTEXT_GAME_MODES, &game_modes, sizeof(game_modes)) ||
        !is_provider(provider))
        return;

    // Kept for the next claim, which starts once the server has answered this one.
    s_provider   = provider;
    s_game_modes = game_modes;
    features::season::claim_ready(provider);
    features::collector::claim_ready(provider, game_modes);
}

void features::claims::stop() { s_provider = nullptr; }

bool features::claims::available() { return s_hooked; }
