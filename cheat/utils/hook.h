#pragma once
#include "log.h"
#include "memory.h"
#include <MinHook.h>

namespace hook {

// Creates (does not enable) a hook at base + rva; false, with the reason logged,
// when the address is unresolved, not code, or refused by MinHook.
template<typename Fn>
bool create(const char* name, uintptr_t base, uintptr_t rva, Fn detour, Fn* original) {
    const uintptr_t target = base + rva;
    if (!rva || !mem::is_executable_address(base, target)) {
        logger::write("[hook] %s: no usable address on this build\n", name);
        return false;
    }
    const MH_STATUS s = MH_CreateHook(reinterpret_cast<void*>(target),
                                      reinterpret_cast<void*>(detour),
                                      reinterpret_cast<void**>(original));
    logger::write("[hook] MH_CreateHook %s=%d at %p\n", name, s, reinterpret_cast<void*>(target));
    return s == MH_OK;
}

// Swaps one vtable entry. MH_DisableHook does not undo it: put the original back on unload.
inline bool replace_slot(void** slot, void* function) {
    DWORD protection = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &protection)) return false;
    InterlockedExchangePointer(slot, function);
    VirtualProtect(slot, sizeof(void*), protection, &protection);
    return true;
}

} // namespace hook
