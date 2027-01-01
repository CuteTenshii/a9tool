#include "features.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <atomic>

namespace {

using EndSession_t = void(*)(void* menus, int32_t reason);

EndSession_t      s_end_session = nullptr;
uintptr_t         s_base        = 0;
std::atomic<bool> s_in_menu{false};
std::atomic<bool> s_requested{false};

// The object that runs the menus, or null unless they are up and can be left.
void* menus_to_leave() {
    uintptr_t app = 0, game = 0, menus = 0;
    if (!mem::safe_read(s_base + offsets::APP_POINTER_RVA, &app, sizeof(app)) || !app ||
        !mem::safe_read(app + offsets::APP_GAME, &game, sizeof(game)) || !game ||
        !mem::safe_read(game + offsets::GAME_MENUS, &menus, sizeof(menus)) ||
        !mem::has_vtable(reinterpret_cast<void*>(menus), s_base + offsets::MENUS_VTABLE_RVA))
        return nullptr;
    const bool ending = mem::read<uint8_t>(menus + offsets::MENUS_ENDING) != 0;
    const auto phase  = mem::read<int32_t>(menus + offsets::MENUS_PHASE);
    if (ending || phase != offsets::MENUS_PHASE_MENU) return nullptr;
    return reinterpret_cast<void*>(menus);
}

} // namespace

void features::reconnect::init(uintptr_t base) {
    s_base = base;
    if (!offsets::END_SESSION_RVA ||
        !mem::is_executable_address(base, base + offsets::END_SESSION_RVA)) {
        logger::write("[reconnect] not available on this build\n");
        return;
    }
    s_end_session = reinterpret_cast<EndSession_t>(base + offsets::END_SESSION_RVA);
}

bool features::reconnect::available() { return s_end_session != nullptr; }

bool features::reconnect::in_menus() { return s_in_menu; }

bool features::reconnect::ready() { return available() && s_in_menu && !s_requested; }

void features::reconnect::request() { s_requested = true; }

void features::reconnect::tick() {
    void* const menus = menus_to_leave();
    s_in_menu = menus != nullptr;
    if (!available() || !s_requested.exchange(false)) return;
    if (!menus) {
        logger::write("[reconnect] cancelled, the game has left its menus\n");
        return;
    }
    features::farm::disable();
    s_in_menu = false;
    logger::write("[reconnect] going back to the splash screen\n");
    s_end_session(menus, offsets::END_SESSION_RESTART);
}
