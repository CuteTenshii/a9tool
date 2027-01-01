#include "screens.h"
#include "daily_event.h"
#include "special_event.h"
#include "../offsets.h"
#include "../utils/caller.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>
#include <atomic>
#include <vector>

namespace {

using game::screens::Screen;
using game::screens::shown_for;

using ScreenOpened_t  = void(*)(void* screen, const void* options);
using ScreenClosing_t = void(*)(void* screen);
using ScreenState_t   = void(*)(void* screen, int32_t state);
using LoopDepth_t     = size_t(*)(void* loop);
using IsClickable_t   = bool(*)(void* screen);

constexpr ULONGLONG kMaxTransitionMs = 3000;

ScreenOpened_t  o_screen_opened  = nullptr;
ScreenClosing_t o_screen_closing = nullptr;
ScreenState_t   o_screen_state   = nullptr;
LoopDepth_t     o_loop_depth     = nullptr;
LoopDepth_t     s_open_depth     = nullptr;
IsClickable_t   s_is_clickable   = nullptr;
uintptr_t       s_base           = 0;
bool            s_hooked         = false;

game::screens::Callbacks s_callbacks{};
std::vector<Screen>      s_screens;
std::atomic<DWORD>       s_game_thread{0};

struct LoopCalls {
    uint32_t passed;
    uint32_t other_caller;
    uint32_t other_thread;
    uint32_t closing;
};
LoopCalls s_loop_calls{};

uintptr_t address(const void* object) { return reinterpret_cast<uintptr_t>(object); }

// Drops the screen and every one that is gone.
void forget(const void* screen) {
    std::erase_if(s_screens, [&](const Screen& s) {
        return s.object == screen || !mem::has_vtable(s.object, s.vtable);
    });
}

bool is_clickable(const Screen& screen) {
    if (screen.state > offsets::SCREEN_STATE_SHOWN) return false;
    const uintptr_t window = mem::read<uintptr_t>(address(screen.object) + offsets::SCREEN_WINDOW);
    uintptr_t       content = 0;
    return mem::safe_read(window + offsets::WINDOW_CONTENT, &content, sizeof(content)) &&
           content && s_is_clickable(screen.object);
}

// The game drops a click made while another screen opens or closes, or starts a broken race.
bool is_changing(const Screen& screen) {
    if (!shown_for(screen, game::screens::SETTLE_MS)) return true;
    const bool moving = screen.state == offsets::SCREEN_STATE_APPEARING ||
                        screen.state == offsets::SCREEN_STATE_LEAVING;
    return moving && !shown_for(screen, kMaxTransitionMs);
}

void remember(void* screen, const char* what, int32_t state) {
    s_game_thread = GetCurrentThreadId();
    forget(screen);
    s_screens.push_back({ screen, mem::read<uintptr_t>(address(screen)), GetTickCount64(),
                          state });
    s_callbacks.changing(s_screens.back(), what);
}

void hk_screen_opened(void* screen, const void* options) {
    hookguard::Scope guard;
    remember(screen, "opened", 0);
    o_screen_opened(screen, options);
}

void hk_screen_state(void* screen, int32_t state) {
    hookguard::Scope guard;
    remember(screen, "changed", state);
    o_screen_state(screen, state);
    s_callbacks.changed(screen, state);
}

void hk_screen_closing(void* screen) {
    hookguard::Scope guard;
    forget(screen);
    o_screen_closing(screen);
}

size_t hk_loop_depth(void* loop) {
    hookguard::Scope guard;
    const uintptr_t caller = address(CALLER_ADDRESS());
    const size_t    depth  = o_loop_depth(loop);
    // A loop on its way out must not be entered again.
    if (caller != s_base + offsets::LOOP_FRAME_RETURN_RVA) {
        ++s_loop_calls.other_caller;
    } else if (GetCurrentThreadId() != s_game_thread) {
        ++s_loop_calls.other_thread;
    } else if (s_open_depth(loop) != depth) {
        ++s_loop_calls.closing;
    } else {
        ++s_loop_calls.passed;
        s_callbacks.between_messages();
    }
    return depth;
}

} // namespace

void game::screens::install_hooks(uintptr_t base, const Callbacks& callbacks) {
    s_base      = base;
    s_callbacks = callbacks;
    for (const uintptr_t rva : { offsets::SCREEN_CLICKABLE_RVA, offsets::LOOP_DEPTH_OPEN_RVA })
        if (!mem::is_executable_address(base, base + rva)) {
            logger::write("[screens] no usable screen functions on this build\n");
            return;
        }
    s_is_clickable = reinterpret_cast<IsClickable_t>(base + offsets::SCREEN_CLICKABLE_RVA);
    s_open_depth   = reinterpret_cast<LoopDepth_t>(base + offsets::LOOP_DEPTH_OPEN_RVA);

    // Without the closing hook a closed screen could still be clicked, so it comes first.
    s_hooked = hook::create("screen_closing", base, offsets::SCREEN_CLOSING_RVA,
                            hk_screen_closing, &o_screen_closing) &&
               hook::create("screen_opened", base, offsets::SCREEN_OPENED_RVA,
                            hk_screen_opened, &o_screen_opened) &&
               hook::create("screen_state", base, offsets::SCREEN_STATE_RVA,
                            hk_screen_state, &o_screen_state) &&
               hook::create("loop_depth", base, offsets::LOOP_DEPTH_RVA,
                            hk_loop_depth, &o_loop_depth);
}

bool game::screens::available() { return s_hooked; }

bool game::screens::shown_for(const Screen& screen, uint64_t ms) {
    return GetTickCount64() - screen.shown_at >= ms;
}

const Screen* game::screens::front() {
    forget(nullptr);
    if (std::any_of(s_screens.begin(), s_screens.end(), is_changing)) return nullptr;
    // A screen under a popup takes no input, so the last one that does is the one in front.
    const auto screen = std::find_if(s_screens.rbegin(), s_screens.rend(), is_clickable);
    return screen == s_screens.rend() ? nullptr : &*screen;
}

const Screen* game::screens::newest() { return s_screens.empty() ? nullptr : &s_screens.back(); }

void* game::screens::topmost(bool (*matches)(const void* screen)) {
    forget(nullptr);
    const auto screen = std::find_if(s_screens.rbegin(), s_screens.rend(),
                                     [&](const Screen& s) { return matches(s.object); });
    return screen == s_screens.rend() ? nullptr : screen->object;
}

void* game::screens::event_hub() {
    return topmost([](const void* screen) {
        return daily_event::is_hub(screen) || daily_event::is_activation_hub(screen);
    });
}

void* game::screens::special_event_hub() { return topmost(special_event::is_hub); }

void* game::screens::clickable(uintptr_t slot, uintptr_t function_rva, uint64_t shown_ms) {
    forget(nullptr);
    const auto screen = std::find_if(s_screens.rbegin(), s_screens.rend(), [&](const Screen& s) {
        uintptr_t function = 0;
        return mem::safe_read(s.vtable + slot, &function, sizeof(function)) &&
               function == s_base + function_rva && shown_for(s, shown_ms) && is_clickable(s);
    });
    return screen == s_screens.rend() ? nullptr : screen->object;
}

void game::screens::log_all(uintptr_t slot) {
    logger::write("[screens] %d open, message loop: %u calls let through, %u from elsewhere, "
                  "%u on another thread, %u while closing\n", static_cast<int>(s_screens.size()),
                  s_loop_calls.passed, s_loop_calls.other_caller, s_loop_calls.other_thread,
                  s_loop_calls.closing);
    const ULONGLONG now = GetTickCount64();
    for (auto s = s_screens.rbegin(); s != s_screens.rend(); ++s) {
        const bool alive    = mem::has_vtable(s->object, s->vtable);
        uintptr_t  function = 0;
        mem::safe_read(s->vtable + slot, &function, sizeof(function));
        logger::write("[screens]   vt=+0x%llx alive=%d clickable=%d shown for %llu ms, slot "
                      "0x%llx=+0x%llx\n", static_cast<unsigned long long>(s->vtable - s_base), alive,
                      alive && is_clickable(*s), now - s->shown_at,
                      static_cast<unsigned long long>(slot),
                      static_cast<unsigned long long>(function - s_base));
    }
}
