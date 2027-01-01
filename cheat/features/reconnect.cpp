#include "reconnect.h"
#include "farm.h"
#include "../game/menus.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <atomic>

namespace {

using EndSession_t = void(*)(void* menus, int32_t reason);

EndSession_t      s_end_session = nullptr;
std::atomic<bool> s_requested{false};

} // namespace

void features::reconnect::init(uintptr_t base) {
    if (!offsets::END_SESSION_RVA ||
        !mem::is_executable_address(base, base + offsets::END_SESSION_RVA)) {
        logger::write("[reconnect] not available on this build\n");
        return;
    }
    s_end_session = reinterpret_cast<EndSession_t>(base + offsets::END_SESSION_RVA);
}

bool features::reconnect::available() { return s_end_session != nullptr; }

bool features::reconnect::ready() { return available() && game::menus::open() && !s_requested; }

void features::reconnect::request() { s_requested = true; }

void features::reconnect::tick() {
    void* const menus = game::menus::refresh();
    if (!available() || !s_requested.exchange(false)) return;
    if (!menus) {
        logger::write("[reconnect] cancelled, the game has left its menus\n");
        return;
    }
    features::farm::disable();
    game::menus::mark_closed();
    logger::write("[reconnect] going back to the splash screen\n");
    s_end_session(menus, offsets::END_SESSION_RESTART);
}
