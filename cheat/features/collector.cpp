#include "features.h"
#include "claim_request.h"
#include "../game/daily_event.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <map>
#include <vector>

bool features::collector::enabled = false;

namespace {

using namespace claim_request;
using game::daily_event::CollectorRewards;

constexpr ULONGLONG kRetryAfterMs = 60 * 1000;

// Laid out like the game's vector of bytes. The request copies it.
struct ByteVector {
    const uint8_t* begin;
    const uint8_t* end;
    const uint8_t* capacity;
};

using ClaimGoals_t = int64_t(*)(void* service, void** event_id, const ByteVector* goals,
                                void* callback);

uintptr_t s_base = 0;

Request  s_request("Collector rewards", features::claims::claim_ready);
Callback s_callback(&s_request);

// By event. Only compared, never followed.
std::map<const void*, ULONGLONG> s_retry_at;

void log_once(bool& logged, const char* what) {
    if (!logged) logger::write("[collector] %s not recognised, rewards skipped\n", what);
    logged = true;
}

void log_state(int events, int ready) {
    static int s_last_events = -1;
    static int s_last_ready  = -1;
    if (events == s_last_events && ready == s_last_ready) return;
    s_last_events = events;
    s_last_ready  = ready;
    logger::write("[collector] special events: %d, rewards to claim: %d\n", events, ready);
}

void* event_service(void* provider) {
    void* service = get_object(services_of(provider), offsets::SERVICES_VT_DAILY_EVENTS);
    if (service && mem::read<uintptr_t>(mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(service)) +
                                        offsets::DAILY_EVENTS_SERVICE_VT_CLAIM_GOALS) ==
                       s_base + offsets::CLAIM_COLLECTOR_REWARDS_RVA)
        return service;

    static bool s_logged = false;
    log_once(s_logged, "claim service");
    return nullptr;
}

} // namespace

void features::collector::init(uintptr_t base) {
    if (!offsets::CLAIM_COLLECTOR_REWARDS_RVA ||
        !mem::is_executable_address(base, base + offsets::CLAIM_COLLECTOR_REWARDS_RVA)) {
        logger::write("[collector] no usable claim function on this build\n");
        return;
    }
    s_base = base;
}

void features::collector::claim_ready(void* provider, void* game_modes) {
    if (!s_base || !enabled || !game_modes) return;

    std::vector<CollectorRewards> events;
    if (!game::daily_event::collector_rewards(game_modes, events)) {
        static bool s_logged = false;
        log_once(s_logged, "special event list");
        return;
    }

    const ULONGLONG         now   = GetTickCount64();
    const CollectorRewards* next  = nullptr;
    int                     ready = 0;
    for (const CollectorRewards& event : events) {
        ready += static_cast<int>(event.ready.size());
        if (!next && !event.ready.empty() && now >= s_retry_at[event.event]) next = &event;
    }
    log_state(static_cast<int>(events.size()), ready);
    if (!next) return;

    void* service = event_service(provider);
    if (!service || !s_request.begin(reinterpret_cast<uintptr_t>(next->event))) return;

    s_retry_at[next->event] = now + kRetryAfterMs;
    logger::write("[collector] claiming %d reward(s), the first is number %d\n",
                  static_cast<int>(next->ready.size()), next->ready.front() + 1);
    // The getter hands over a counted reference and the request releases it.
    void*            event_id = get_object(next->event, offsets::SPECIAL_EVENT_VT_ID);
    const uint8_t*   first    = next->ready.data();
    const uint8_t*   last     = first + next->ready.size();
    const ByteVector goals{ first, last, last };
    CallbackRef      callback{ &s_callback, {} };
    reinterpret_cast<ClaimGoals_t>(s_base + offsets::CLAIM_COLLECTOR_REWARDS_RVA)(
        service, &event_id, &goals, &callback);
}

bool features::collector::available() { return s_base != 0 && features::claims::available(); }
