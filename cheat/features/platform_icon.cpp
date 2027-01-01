#include "platform_icon.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"

bool features::platform_icon::real_enabled = false;

namespace {

// The game's resource path. Only its own functions fill and free it.
struct Path {
    alignas(8) uint8_t bytes[offsets::PATH_SIZE];
};

using ShowIcon_t   = int64_t(*)(void** screen, int32_t platform, void* icon, int32_t style,
                                bool a5, bool a6);
using IconPath_t   = Path*(*)(Path* out, int32_t platform, int32_t style);
using LoadIcon_t   = int64_t(*)(void** screen, void* icon, const Path* path);
using LoadLayout_t = void*(*)(void* result, void* screen, const Path* path);
using FreePath_t   = void(*)(void* contents);

constexpr int32_t kFirstPlatform = 1;
constexpr int32_t kLastPlatform  = 9;

ShowIcon_t   o_show_icon   = nullptr;
LoadIcon_t   o_load_icon   = nullptr;
LoadLayout_t o_load_layout = nullptr;
uintptr_t    s_base        = 0;
bool         s_hooked      = false;

// The player whose icon is being shown, and the thread doing it: the two loaders below are
// used for every other icon too.
volatile DWORD s_thread   = 0;
int32_t        s_platform = 0;
int32_t        s_style    = 0;
bool           s_loaded   = false;

bool showing_icon() { return s_thread == GetCurrentThreadId(); }

void log_once(int32_t platform, bool loaded) {
    static uint32_t s_logged = 0;
    const uint32_t  bit      = 1u << platform;
    if (s_logged & bit) return;
    s_logged |= bit;
    logger::write("[platform icon] platform %d: %s\n", platform,
                  loaded ? "real icon shown" : "no such icon in this version, generic kept");
}

int64_t hk_show_icon(void** screen, int32_t platform, void* icon, int32_t style, bool a5, bool a6) {
    hookguard::Scope guard;
    if (!features::platform_icon::real_enabled || s_thread != 0 || platform < kFirstPlatform ||
        platform > kLastPlatform)
        return o_show_icon(screen, platform, icon, style, a5, a6);

    s_platform = platform;
    s_style    = style;
    s_thread   = GetCurrentThreadId();
    const int64_t result = o_show_icon(screen, platform, icon, style, a5, a6);
    s_thread = 0;
    return result;
}

void* hk_load_layout(void* result, void* screen, const Path* path) {
    hookguard::Scope guard;
    void* const ret = o_load_layout(result, screen, path);
    if (showing_icon())
        s_loaded = *(static_cast<const uint8_t*>(result) + offsets::LAYOUT_RESULT_OK) != 0;
    return ret;
}

int64_t hk_load_icon(void** screen, void* icon, const Path* path) {
    hookguard::Scope guard;
    if (!showing_icon()) return o_load_icon(screen, icon, path);

    Path real{};
    reinterpret_cast<IconPath_t>(s_base + offsets::PLATFORM_ICON_PATH_RVA)(&real, s_platform,
                                                                           s_style);
    s_loaded       = false;
    int64_t result = o_load_icon(screen, icon, &real);
    reinterpret_cast<FreePath_t>(s_base + offsets::FREE_PATH_RVA)(real.bytes +
                                                                 offsets::PATH_CONTENTS);
    log_once(s_platform, s_loaded);
    if (!s_loaded) result = o_load_icon(screen, icon, path);
    return result;
}

} // namespace

void features::platform_icon::install_hook(uintptr_t base) {
    if (!mem::is_executable_address(base, base + offsets::PLATFORM_ICON_PATH_RVA) ||
        !mem::is_executable_address(base, base + offsets::FREE_PATH_RVA)) {
        logger::write("[platform icon] no usable icon functions on this build\n");
        return;
    }
    s_base   = base;
    s_hooked = hook::create("load_layout", base, offsets::LOAD_LAYOUT_RVA, hk_load_layout,
                            &o_load_layout) &&
               hook::create("load_icon", base, offsets::LOAD_ICON_RVA, hk_load_icon,
                            &o_load_icon) &&
               hook::create("show_platform_icon", base, offsets::SHOW_PLATFORM_ICON_RVA,
                            hk_show_icon, &o_show_icon);
}

bool features::platform_icon::available() { return s_hooked; }
