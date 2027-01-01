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

// A vtable entry of the game that is replaced while the tool is loaded.
class VtableEntry {
public:
    // False, with the reason logged, when the entry does not hold the expected function.
    bool replace(const char* name, uintptr_t address, uintptr_t expected, void* function) {
        uintptr_t actual = 0;
        if (!mem::safe_read(address, &actual, sizeof(actual)) || actual != expected) {
            logger::write("[hook] %s: vtable entry not recognised on this build\n", name);
            return false;
        }
        void** const slot = reinterpret_cast<void**>(address);
        if (!replace_slot(slot, function)) {
            logger::write("[hook] %s: vtable is not writable\n", name);
            return false;
        }
        m_name     = name;
        m_slot     = slot;
        m_original = reinterpret_cast<void*>(expected);
        logger::write("[hook] %s: vtable entry replaced\n", name);
        return true;
    }

    void restore() {
        if (!m_slot) return;
        if (!replace_slot(m_slot, m_original))
            logger::write("[hook] WARNING: %s: vtable entry could not be restored\n", m_name);
        m_slot = nullptr;
    }

    bool replaced() const { return m_slot != nullptr; }

private:
    const char* m_name     = nullptr;
    void**      m_slot     = nullptr;
    void*       m_original = nullptr;
};

} // namespace hook
