#include "features.h"
#include "claim_request.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <map>
#include <vector>

bool features::map_rewards::enabled = false;

namespace {

using namespace claim_request;
using mem::vcall;

// Far above any real count; stops a walk over a vector that is not one.
constexpr ptrdiff_t kMaxItems     = 512;
constexpr ULONGLONG kRetryAfterMs = 10 * 60 * 1000;

using ClaimSatellite_t = int64_t(*)(void* service, const int32_t* id, void* callback);

uintptr_t s_base = 0;

Request  s_request("Career map reward", features::claims::claim_ready);
Callback s_callback(&s_request);

std::vector<int32_t>         s_ready;
std::map<int32_t, ULONGLONG> s_retry_at;

void log_once(bool& logged, const char* what) {
    if (!logged) logger::write("[map] %s not recognised, map rewards skipped\n", what);
    logged = true;
}

bool is_a(void* object, uintptr_t vtable_rva) {
    uintptr_t vtable = 0;
    return object &&
           mem::safe_read(reinterpret_cast<uintptr_t>(object), &vtable, sizeof(vtable)) &&
           vtable == s_base + vtable_rva;
}

// False when the vector or one of its objects is not of the expected kind.
template<typename Visit>
bool for_each(void* owner, uintptr_t vector_offset, uintptr_t item_vtable_rva, Visit visit) {
    void** range[2] = {};
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(owner) + vector_offset, range, sizeof(range)) ||
        range[1] < range[0] || range[1] - range[0] > kMaxItems)
        return false;
    for (void** item = range[0]; item != range[1]; ++item)
        if (!is_a(*item, item_vtable_rva) || !visit(*item)) return false;
    return true;
}

void* career_of(void* game_modes) {
    // Some of the game's getters write a flag after the pointer, so leave room for one.
    void* out[4] = {};
    vcall<void*>(game_modes, offsets::MODES_VT_CAREER, static_cast<void*>(out));
    return out[0];
}

bool collect_event(void* event, int& total) {
    if (!vcall<bool>(event, offsets::EVENT_VT_HAS_SATELLITE)) return true;
    ++total;
    if (!vcall<bool>(event, offsets::EVENT_VT_SATELLITE_CLAIMABLE)) return true;
    int32_t id = 0;
    vcall<void*>(event, offsets::EVENT_VT_ID, &id);
    s_ready.push_back(id);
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

    void*       career   = career_of(game_modes);
    static bool s_logged = false;
    if (!is_a(career, offsets::CAREER_VTABLE_RVA)) {
        log_once(s_logged, "career");
        return;
    }

    int        total = 0;
    const bool known = for_each(
        career, offsets::CAREER_SEASONS, offsets::CAREER_SEASON_VTABLE_RVA, [&](void* season) {
            return for_each(season, offsets::CAREER_SEASON_EVENTS, offsets::CAREER_EVENT_VTABLE_RVA,
                            [&](void* event) { return collect_event(event, total); });
        });
    if (!known) {
        s_ready.clear();
        log_once(s_logged, "career event list");
        return;
    }
    log_state(total);
}

void features::map_rewards::claim_ready(void* provider) {
    if (!s_base || !enabled) return;

    const ULONGLONG now = GetTickCount64();
    while (!s_ready.empty() && now < s_retry_at[s_ready.back()]) s_ready.pop_back();
    if (s_ready.empty()) return;

    void*         service = career_service(provider);
    const int32_t id      = s_ready.back();
    if (!service || !s_request.begin(static_cast<uint32_t>(id))) return;

    s_ready.pop_back();
    s_retry_at[id] = now + kRetryAfterMs;
    logger::write("[map] claiming career map reward %d\n", id);
    CallbackRef callback{ &s_callback, {} };
    reinterpret_cast<ClaimSatellite_t>(s_base + offsets::CLAIM_SATELLITE_REWARD_RVA)(
        service, &id, &callback);
}

bool features::map_rewards::available() { return s_base != 0 && features::claims::available(); }
