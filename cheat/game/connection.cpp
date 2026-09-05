#include "connection.h"
#include "../offsets.h"
#include "../features/features.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <MinHook.h>
#include <windows.h>

namespace game::connection {

int32_t last_requested = -1;
int32_t last_forced    = -1;
bool    hook_live      = false;

} // namespace game::connection

// sub_141e46310(this, newState). The current state lives at this+0x7bc; the
// function early-outs when the new state equals it, then logs the transition
// through the enum-name helper before notifying observers.
using SetConnState_t = int64_t(*)(void*, int32_t);
static SetConnState_t o_set_conn_state = nullptr;

const char* game::connection::state_name(int32_t s) {
    switch (s) {
    case offsets::CONN_ONLINE:       return "Online";
    case offsets::CONN_CONNECTING:   return "Connecting";
    case offsets::CONN_BUSY:         return "Busy";
    case offsets::CONN_OFFLINE:      return "Offline";
    case offsets::CONN_OFFLINE_MODE: return "OfflineMode";
    case offsets::CONN_TERMINATING:  return "Terminating";
    default:                         return "?";
    }
}

static int64_t hk_set_conn_state(void* self, int32_t new_state) {
    hookguard::Scope guard;

    game::connection::last_requested = new_state;

    // Log the transitions themselves, not just the ones we block: without this
    // there is no way to tell "the hook never fired" from "the game never tried
    // to go offline". Bounded so a flapping connection cannot fill the log.
    static int s_logged = 0;
    if (s_logged < 40) {
        ++s_logged;
        logger::write("[conn] state -> %s (%d)%s\n",
                      game::connection::state_name(new_state), new_state,
                      features::online::enabled ? "  [force-online ON]" : "");
    }

    if (features::online::enabled &&
        (new_state == offsets::CONN_OFFLINE || new_state == offsets::CONN_OFFLINE_MODE)) {
        // Report Online instead. Substituting rather than dropping the call keeps
        // the state machine consistent: observers still fire, they just see a
        // state that never gates the offline UI.
        if (game::connection::last_forced != new_state) {
            game::connection::last_forced = new_state;
            logger::write("[conn] blocking transition to %s, reporting Online instead\n",
                          game::connection::state_name(new_state));
        }
        return o_set_conn_state(self, offsets::CONN_ONLINE);
    }

    return o_set_conn_state(self, new_state);
}

void game::connection::install_hooks(uintptr_t base) {
    uintptr_t target = base + offsets::CONN_SET_STATE_RVA;
    if (!mem::is_executable_address(base, target)) {
        logger::write("[conn] setter target %p is not in an executable section - not hooking\n",
                      reinterpret_cast<void*>(target));
        return;
    }

    MH_STATUS s = MH_CreateHook(reinterpret_cast<void*>(target),
                                reinterpret_cast<void*>(hk_set_conn_state),
                                reinterpret_cast<void**>(&o_set_conn_state));
    logger::write("[conn] MH_CreateHook set_connection_state=%d at %p\n",
                  s, reinterpret_cast<void*>(target));
    hook_live = (s == MH_OK);
}
