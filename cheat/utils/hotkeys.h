#pragma once
#include <windows.h>
#include <atomic>
#include <initializer_list>

namespace hotkeys {

struct Hotkey {
    int               vk;
    std::atomic<bool> pressed{ false };

    explicit Hotkey(int key) : vk(key) {}
};

inline Hotkey toggle_menu{ VK_INSERT };
inline Hotkey unload{ VK_END };

// Until the window procedure is hooked, or if it never is, polling is all there is.
inline std::atomic<bool> window_hooked{ false };

inline void on_message(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return;

    const bool auto_repeat = (HIWORD(lp) & KF_REPEAT) != 0;
    if (auto_repeat) return;

    for (Hotkey* key : { &toggle_menu, &unload })
        if (wp == static_cast<WPARAM>(key->vk)) key->pressed = true;
}

// True once per press. Each key must have a single consumer.
inline bool consume(Hotkey& key) {
    if (!window_hooked) return (GetAsyncKeyState(key.vk) & 1) != 0;
    return key.pressed.exchange(false);
}

} // namespace hotkeys
