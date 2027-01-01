#include "autopilot.h"
#include "farm.h"
#include "../game/race.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <windows.h>
#include <atomic>

bool features::autopilot::enabled = false;

namespace {

using QueryInterface_t = uintptr_t(*)(uintptr_t object, const uint64_t* id);
using SetMode_t        = void(*)(uintptr_t controller, int32_t mode);
using GetMode_t        = int32_t(*)(uintptr_t controller);

uintptr_t s_base = 0;

uintptr_t         s_controller    = 0;
int32_t           s_previous_mode = 0;
std::atomic<bool> s_engaged{false};
std::atomic<bool> s_releasing{false};

bool read_slot(uintptr_t object, uintptr_t offset, uintptr_t& fn) {
    uintptr_t vtable = 0;
    return mem::safe_read(object, &vtable, sizeof(vtable)) &&
           mem::safe_read(vtable + offset, &fn, sizeof(fn)) &&
           mem::is_executable_address(s_base, fn);
}

// 0 when the player is not driven by the controller class these slots come from.
uintptr_t controller_of(uintptr_t player) {
    uintptr_t query = 0;
    if (!player || !read_slot(player, 0, query)) return 0;

    const uint64_t  id         = offsets::DRIVE_CONTROLLER_ID;
    const uintptr_t controller = reinterpret_cast<QueryInterface_t>(query)(player, &id);

    uintptr_t set_mode = 0, get_mode = 0;
    if (controller &&
        read_slot(controller, offsets::DRIVE_VT_SET_MODE, set_mode) &&
        read_slot(controller, offsets::DRIVE_VT_GET_MODE, get_mode) &&
        set_mode == s_base + offsets::DRIVE_SET_MODE_RVA &&
        get_mode == s_base + offsets::DRIVE_GET_MODE_RVA)
        return controller;

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[autopilot] unusable controller %p (set=%p get=%p) - standing down\n",
                      reinterpret_cast<void*>(controller), reinterpret_cast<void*>(set_mode),
                      reinterpret_cast<void*>(get_mode));
    }
    return 0;
}

void switch_mode(uintptr_t controller, int32_t from, int32_t to) {
    reinterpret_cast<SetMode_t>(s_base + offsets::DRIVE_SET_MODE_RVA)(controller, to);

    // Capped: the game could keep setting a mode of its own.
    static int s_logged = 0;
    if (s_logged < 40) {
        ++s_logged;
        logger::write("[autopilot] drive mode %d -> %d\n", from, to);
    }
}

} // namespace

void features::autopilot::init(uintptr_t base) { s_base = base; }

void features::autopilot::tick(uintptr_t player) {
    const bool wanted = (enabled || features::farm::driving()) && !s_releasing.load();
    if (!wanted && !s_engaged.load()) return;

    const uintptr_t controller = controller_of(player);
    if (!controller) return;

    const int32_t mode = reinterpret_cast<GetMode_t>(
        s_base + offsets::DRIVE_GET_MODE_RVA)(controller);

    if (wanted) {
        const bool new_race = controller != s_controller;
        if (!s_engaged.load() || new_race || mode != offsets::DRIVE_MODE_AUTOPILOT) {
            s_controller    = controller;
            s_previous_mode = mode;
            s_engaged.store(true);
        }
        if (mode != offsets::DRIVE_MODE_AUTOPILOT)
            switch_mode(controller, mode, offsets::DRIVE_MODE_AUTOPILOT);
        return;
    }

    // Any other mode or controller means the game has moved on by itself.
    if (controller == s_controller && mode == offsets::DRIVE_MODE_AUTOPILOT &&
        s_previous_mode != mode)
        switch_mode(controller, mode, s_previous_mode);
    s_engaged.store(false);
}

void features::autopilot::release() {
    constexpr ULONGLONG kTimeoutMs = 500;

    s_releasing.store(true);
    const ULONGLONG deadline = GetTickCount64() + kTimeoutMs;
    while (s_engaged.load() && game::race_running() && GetTickCount64() < deadline)
        Sleep(5);
    if (s_engaged.load() && game::race_running())
        logger::write("[autopilot] could not restore the drive mode before unloading\n");
}
