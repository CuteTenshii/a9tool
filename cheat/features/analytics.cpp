#include "analytics.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <atomic>

bool features::analytics::block_enabled = true;

namespace {

using SendAnalytics_t = void*(*)(void* connection, void* result, void** events);
using FreeEvents_t    = void(*)(void** events);

SendAnalytics_t       o_send_analytics = nullptr;
FreeEvents_t          s_free_events    = nullptr;
bool                  s_hooked         = false;
std::atomic<uint32_t> s_blocked{0};

// Sent empty, never dropped: requests are numbered, and a missing number makes the game
// resynchronize with the server and hang.
void* hk_send_analytics(void* connection, void* result, void** events) {
    hookguard::Scope guard;
    if (features::analytics::block_enabled) {
        const auto count = static_cast<uint32_t>(static_cast<void**>(events[1]) -
                                                 static_cast<void**>(events[0]));
        s_free_events(events);
        s_blocked += count;
        logger::write("[analytics] %u events removed from a report, %u so far\n", count,
                      s_blocked.load());
    }
    return o_send_analytics(connection, result, events);
}

} // namespace

void features::analytics::install_hook(uintptr_t base) {
    const uintptr_t free_events = base + offsets::FREE_ANALYTICS_EVENTS_RVA;
    if (!offsets::FREE_ANALYTICS_EVENTS_RVA || !mem::is_executable_address(base, free_events)) {
        logger::write("[analytics] no usable cleanup function on this build\n");
        return;
    }
    s_free_events = reinterpret_cast<FreeEvents_t>(free_events);
    s_hooked = hook::create("send_analytics", base, offsets::SEND_ANALYTICS_RVA,
                            hk_send_analytics, &o_send_analytics);
}

bool features::analytics::available() { return s_hooked; }
