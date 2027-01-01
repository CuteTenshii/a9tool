#include "menus.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include <atomic>

namespace {

uintptr_t         s_base = 0;
std::atomic<bool> s_open{false};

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

void game::menus::init(uintptr_t base) { s_base = base; }

void* game::menus::refresh() {
    void* const menus = menus_to_leave();
    s_open = menus != nullptr;
    return menus;
}

bool game::menus::open() { return s_open; }

void game::menus::mark_closed() { s_open = false; }
