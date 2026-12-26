#include "features.h"
#include "claim_request.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"

bool features::season::enabled = false;

namespace {

using namespace claim_request;
using mem::vcall;

using ClaimPending_t = int64_t(*)(void* service, void** season_id, bool, void* callback);
using ShowTierPopup_t = void*(*)(void* task, void* result);

ShowTierPopup_t o_show_tier_popup = nullptr;

uintptr_t s_base = 0;

Request  s_request("Legend Season rewards", features::claims::claim_ready);
Callback s_callback(&s_request);

uintptr_t vtable_of(void* object) {
    return mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(object));
}

// Null when no season is running.
void* current_season(void* provider) {
    void* seasons = get_object(provider, offsets::PROVIDER_VT_SEASONS);
    void* season  = seasons ? get_object(seasons, offsets::SEASONS_VT_CURRENT) : nullptr;
    if (!season || vtable_of(season) == s_base + offsets::SEASON_VTABLE_RVA) return season;

    static bool s_logged = false;
    if (!s_logged) logger::write("[season] season object not recognised, rewards skipped\n");
    s_logged = true;
    return nullptr;
}

void* season_service(void* provider) {
    void* service = get_object(services_of(provider), offsets::SERVICES_VT_SEASON);
    if (service && mem::read<uintptr_t>(vtable_of(service) + offsets::SEASON_SERVICE_VT_CLAIM) ==
                       s_base + offsets::CLAIM_SEASON_REWARDS_RVA)
        return service;

    static bool s_logged = false;
    if (!s_logged) logger::write("[season] claim service not recognised, rewards skipped\n");
    s_logged = true;
    return nullptr;
}

void log_state(bool running, bool claimable) {
    static int s_last  = -1;
    const int  current = running * 2 + claimable;
    if (current == s_last) return;
    s_last = current;
    logger::write("[season] season running=%d, rewards to claim=%d\n", running, claimable);
}

// Special event passes share the popup, but their rewards are not claimed here.
bool is_legend_season(void* season) {
    struct { int32_t id; bool present; } event{};
    vcall<void*>(season, offsets::SEASON_VT_EVENT, static_cast<void*>(&event));
    return !event.present;
}

void* hk_show_tier_popup(void* task, void* result) {
    hookguard::Scope guard;
    void* season = mem::read<void*>(reinterpret_cast<uintptr_t>(task) +
                                    offsets::TIER_POPUP_TASK_SEASON);
    if (!features::season::enabled || !season || !is_legend_season(season))
        return o_show_tier_popup(task, result);

    logger::write("[season] skipped the tier popup\n");
    mem::write<uint8_t>(reinterpret_cast<uintptr_t>(result) + offsets::TIER_POPUP_RESULT_SHOWN, 0);
    return result;
}

} // namespace

void features::season::init(uintptr_t base) {
    if (!offsets::CLAIM_SEASON_REWARDS_RVA ||
        !mem::is_executable_address(base, base + offsets::CLAIM_SEASON_REWARDS_RVA)) {
        logger::write("[season] no usable claim function on this build\n");
        return;
    }
    s_base = base;
    hook::create("show_tier_popup", base, offsets::SHOW_TIER_POPUP_RVA,
                 hk_show_tier_popup, &o_show_tier_popup);
}

void features::season::claim_ready(void* provider) {
    if (!s_base || !enabled) return;

    void*      season    = current_season(provider);
    const bool claimable = season && vcall<bool>(season, offsets::SEASON_VT_CLAIMABLE);
    log_state(season != nullptr, claimable);
    if (!claimable) return;

    void* service = season_service(provider);
    if (!service || !s_request.begin(0)) return;

    logger::write("[season] claiming the pending rewards\n");
    // The getter hands over a counted reference and the request releases it.
    void* season_id = get_object(season, offsets::SEASON_VT_ID);
    CallbackRef callback{ &s_callback, {} };
    // The same flag the CLAIM NOW button sends.
    reinterpret_cast<ClaimPending_t>(s_base + offsets::CLAIM_SEASON_REWARDS_RVA)(
        service, &season_id, false, &callback);
}

bool features::season::available() { return s_base != 0 && features::claims::available(); }
