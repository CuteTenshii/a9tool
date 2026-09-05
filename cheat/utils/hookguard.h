#pragma once
#include <windows.h>

// Keeps track of how many game threads are currently executing inside one of our
// hook bodies. MinHook relocates instruction pointers when a hook is disabled, so
// it handles a thread parked *in the trampoline* — but a thread already running
// our C++ (mid-nitro_refill, say) would return into freed memory once the DLL
// unloads. Shutdown waits for this to reach zero before letting that happen.
namespace hookguard {

inline volatile LONG g_active = 0;

struct Scope {
    Scope()  noexcept { InterlockedIncrement(&g_active); }
    ~Scope() noexcept { InterlockedDecrement(&g_active); }
    Scope(const Scope&)            = delete;
    Scope& operator=(const Scope&) = delete;
};

// Waits for every hook body to return. Returns false on timeout, in which case
// unloading is not safe and the caller should say so rather than pretend.
inline bool drain(DWORD timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    while (InterlockedCompareExchange(&g_active, 0, 0) != 0) {
        if (GetTickCount64() >= deadline) return false;
        Sleep(5);
    }
    return true;
}

} // namespace hookguard
