#pragma once
#include <windows.h>
#include <cstdint>
#include <initializer_list>
#include <iterator>

namespace mem {

    uintptr_t module_base(const char* module_name = nullptr);

    // IDA-style pattern scan: pattern = "48 8B 05 ? ? ? ? 48"
    uintptr_t pattern_scan(uintptr_t base, size_t size, const char* pattern);
    uintptr_t pattern_scan_module(const char* module, const char* pattern);

    // Typed direct read/write (we are internal — no ReadProcessMemory needed)
    template<typename T>
    T read(uintptr_t addr) {
        return *reinterpret_cast<T*>(addr);
    }

    template<typename T>
    void write(uintptr_t addr, T val) {
        *reinterpret_cast<T*>(addr) = val;
    }

    // Dereference a pointer chain: base → [+off0] → [+off1] → ... read<T>(+offN)
    template<typename T>
    T read_chain(uintptr_t base, std::initializer_list<uintptr_t> offsets) {
        uintptr_t cur = base;
        auto it = offsets.begin();
        for (; it != offsets.end(); ++it) {
            if (std::next(it) == offsets.end())
                return read<T>(cur + *it);
            cur = read<uintptr_t>(cur + *it);
            if (!cur) return T{};
        }
        return T{};
    }

    // Resolve a RIP-relative instruction operand (common pattern after AOB scan)
    // Reads the 4-byte offset at addr+instrOffset, then returns addr + instrLen + offset
    uintptr_t rip_relative(uintptr_t addr, int instr_offset = 3, int instr_len = 7);

} // namespace mem
