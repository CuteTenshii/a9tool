#include "season.h"
#include "claim_request.h"
#include "claims.h"
#include "farm.h"
#include "season_rewards.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <map>
#include <string>
#include <vector>

bool features::season::enabled              = false;
bool features::season::event_passes_enabled = false;
bool features::season::missions_enabled     = false;

namespace {

using namespace claim_request;
using features::season_rewards::pending_rewards;
using mem::vcall;

constexpr ULONGLONG kRetryAfterMs = 60 * 1000;

// Far above any real count; stops a walk over a vector that is not one.
constexpr ptrdiff_t kMaxSeasons  = 64;
constexpr ptrdiff_t kMaxEpisodes = 64;

// Stands for the reward for finishing every episode. Real ids are one byte.
constexpr int kAllEpisodes = 0x100;

using ClaimPending_t     = int64_t(*)(void* service, void** season_id, bool, void* callback);
using ClaimEpisode_t     = int64_t(*)(void* service, void** season_id, const uint8_t* episode,
                                      void* callback);
using ClaimAllEpisodes_t = int64_t(*)(void* service, void** season_id, void* callback);
using ShowTierPopup_t    = void*(*)(void* task, void* result);

ShowTierPopup_t o_show_tier_popup = nullptr;

uintptr_t s_base = 0;

Request  s_request("Legend Season rewards", features::claims::claim_ready);
Callback s_callback(&s_request);
Request  s_pass_request("Event pass rewards", features::claims::claim_ready);
Callback s_pass_callback(&s_pass_request);
Request  s_missions_request("Season missions", features::claims::claim_ready);
Callback s_missions_callback(&s_missions_request);

std::map<int32_t, ULONGLONG> s_pass_retry_at;
std::map<int, ULONGLONG>     s_episode_retry_at;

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

// Null unless the service's slot holds the request at this RVA.
void* season_service(void* provider, uintptr_t slot, uintptr_t request_rva) {
    void* service = get_object(services_of(provider), offsets::SERVICES_VT_SEASON);
    if (service && mem::read<uintptr_t>(vtable_of(service) + slot) == s_base + request_rva)
        return service;

    static bool s_logged = false;
    if (!s_logged) logger::write("[season] claim service not recognised, rewards skipped\n");
    s_logged = true;
    return nullptr;
}

void* tier_service(void* provider) {
    return season_service(provider, offsets::SEASON_SERVICE_VT_CLAIM,
                          offsets::CLAIM_SEASON_REWARDS_RVA);
}

void log_state(bool running, bool claimable) {
    static int s_last  = -1;
    const int  current = running * 2 + claimable;
    if (current == s_last) return;
    s_last = current;
    logger::write("[season] season running=%d, rewards to claim=%d\n", running, claimable);
}

struct PassEvent { int32_t id; bool present; };

// The event a pass belongs to. Not present for the Legend Season.
PassEvent event_of(void* season) {
    PassEvent event{};
    vcall<void*>(season, offsets::SEASON_VT_EVENT, static_cast<void*>(&event));
    return event;
}

struct Pass { void* season; int32_t event; };

bool read_event_passes(void* provider, std::vector<Pass>& passes) {
    void* seasons = get_object(provider, offsets::PROVIDER_VT_SEASONS);
    if (!mem::has_vtable(seasons, s_base + offsets::SEASONS_VTABLE_RVA)) return false;

    void** range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(seasons) + offsets::SEASONS_LIST, range,
                        sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxSeasons)
        return false;
    for (void** item = range[0]; item != range[1]; ++item) {
        if (!mem::has_vtable(*item, s_base + offsets::SEASON_VTABLE_RVA)) return false;
        const PassEvent event = event_of(*item);
        if (event.present && vcall<bool>(*item, offsets::SEASON_VT_RUNNING))
            passes.push_back({ *item, event.id });
    }
    return true;
}

void log_passes(int running, int claimable) {
    static int s_last_running   = -1;
    static int s_last_claimable = -1;
    if (running == s_last_running && claimable == s_last_claimable) return;
    s_last_running   = running;
    s_last_claimable = claimable;
    logger::write("[season] event passes running: %d, with rewards to claim: %d\n", running,
                  claimable);
}

void send_claim(void* service, void* season, Callback& answer) {
    // The getter hands over a counted reference and the request releases it.
    void* season_id = get_object(season, offsets::SEASON_VT_ID);
    CallbackRef callback{ &answer, {} };
    // The same flag the CLAIM NOW button sends.
    reinterpret_cast<ClaimPending_t>(s_base + offsets::CLAIM_SEASON_REWARDS_RVA)(
        service, &season_id, false, &callback);
}

void claim_legend_season(void* provider) {
    void*      season    = current_season(provider);
    const bool claimable = season && vcall<bool>(season, offsets::SEASON_VT_CLAIMABLE);
    log_state(season != nullptr, claimable);
    if (!claimable) return;

    void* service = tier_service(provider);
    if (!service || !s_request.begin(0, pending_rewards(provider, season))) return;

    logger::write("[season] claiming the pending rewards\n");
    send_claim(service, season, s_callback);
}

void claim_event_passes(void* provider) {
    std::vector<Pass> passes;
    if (!read_event_passes(provider, passes)) {
        static bool s_logged = false;
        if (!s_logged) logger::write("[season] pass list not recognised, event passes skipped\n");
        s_logged = true;
        return;
    }

    const ULONGLONG now       = GetTickCount64();
    const Pass*     next      = nullptr;
    int             claimable = 0;
    for (const Pass& pass : passes) {
        if (!vcall<bool>(pass.season, offsets::SEASON_VT_CLAIMABLE)) continue;
        ++claimable;
        if (!next && now >= s_pass_retry_at[pass.event]) next = &pass;
    }
    log_passes(static_cast<int>(passes.size()), claimable);
    if (!next) return;

    void* service = tier_service(provider);
    if (!service || !s_pass_request.begin(static_cast<uint32_t>(next->event),
                                          pending_rewards(provider, next->season)))
        return;

    s_pass_retry_at[next->event] = now + kRetryAfterMs;
    logger::write("[season] claiming the pass rewards of event %d\n", next->event);
    send_claim(service, next->season, s_pass_callback);
}

// The episodes whose reward can be claimed, then kAllEpisodes when that one can be too.
bool read_claimable_episodes(void* season, std::vector<int>& claimable) {
    void** range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(season) + offsets::SEASON_EPISODES, range,
                        sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxEpisodes)
        return false;
    for (void** item = range[0]; item != range[1]; ++item) {
        if (!mem::has_vtable(*item, s_base + offsets::EPISODE_VTABLE_RVA)) return false;
        if (vcall<uint8_t>(*item, offsets::EPISODE_VT_STATE) != offsets::EPISODE_CLAIMABLE)
            continue;
        uint8_t id = 0;
        vcall<void*>(*item, offsets::EPISODE_VT_ID, &id);
        claimable.push_back(id);
    }
    if (vcall<uint8_t>(season, offsets::SEASON_VT_ALL_EPISODES_STATE) ==
        offsets::EPISODE_CLAIMABLE)
        claimable.push_back(kAllEpisodes);
    return true;
}

void log_missions(int claimable) {
    static int s_last = -1;
    if (claimable == s_last) return;
    s_last = claimable;
    logger::write("[season] mission rewards to claim: %d\n", claimable);
}

void send_mission_claim(void* service, void* season, int episode) {
    // Released by the request, like the one in send_claim.
    void*       season_id = get_object(season, offsets::SEASON_VT_ID);
    CallbackRef callback{ &s_missions_callback, {} };
    if (episode == kAllEpisodes) {
        reinterpret_cast<ClaimAllEpisodes_t>(s_base + offsets::CLAIM_ALL_EPISODES_RVA)(
            service, &season_id, &callback);
        return;
    }
    const auto id = static_cast<uint8_t>(episode);
    reinterpret_cast<ClaimEpisode_t>(s_base + offsets::CLAIM_EPISODE_RVA)(
        service, &season_id, &id, &callback);
}

void claim_missions(void* provider) {
    void* season = current_season(provider);
    if (!season) return;

    std::vector<int> claimable;
    if (!read_claimable_episodes(season, claimable)) {
        static bool s_logged = false;
        if (!s_logged) logger::write("[season] episodes not recognised, missions skipped\n");
        s_logged = true;
        return;
    }
    log_missions(static_cast<int>(claimable.size()));

    const ULONGLONG now = GetTickCount64();
    for (const int episode : claimable) {
        if (now < s_episode_retry_at[episode]) continue;

        const bool all     = episode == kAllEpisodes;
        void*      service = all ? season_service(provider,
                                                  offsets::SEASON_SERVICE_VT_CLAIM_ALL_EPISODES,
                                                  offsets::CLAIM_ALL_EPISODES_RVA)
                                 : season_service(provider,
                                                  offsets::SEASON_SERVICE_VT_CLAIM_EPISODE,
                                                  offsets::CLAIM_EPISODE_RVA);
        // The game numbers the episodes from 1 on screen.
        const std::string name = all ? "All episodes" : "Episode " + std::to_string(episode + 1);
        if (!service || !s_missions_request.begin(static_cast<uint64_t>(episode), name)) return;

        s_episode_retry_at[episode] = now + kRetryAfterMs;
        logger::write("[season] claiming the mission reward: %s\n", name.c_str());
        send_mission_claim(service, season, episode);
        return;
    }
}

// The farm would stop at the popup. Its rewards stay claimable when it is skipped.
bool skips_popup(void* season) {
    if (features::farm::enabled()) return true;
    return event_of(season).present ? features::season::event_passes_enabled
                                    : features::season::enabled;
}

void* hk_show_tier_popup(void* task, void* result) {
    hookguard::Scope guard;
    void* season = mem::read<void*>(reinterpret_cast<uintptr_t>(task) +
                                    offsets::TIER_POPUP_TASK_SEASON);
    if (!season || !skips_popup(season))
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
    if (!s_base) return;
    if (enabled) claim_legend_season(provider);
    if (event_passes_enabled) claim_event_passes(provider);
    if (missions_enabled) claim_missions(provider);
}

bool features::season::available() { return s_base != 0 && features::claims::available(); }
