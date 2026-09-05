#include "memory.h"
#include <psapi.h>
#include <cstdlib>
#include <vector>

uintptr_t mem::module_base(const char* module_name) {
    return reinterpret_cast<uintptr_t>(GetModuleHandleA(module_name));
}

namespace {

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

uintptr_t mem::pattern_scan(uintptr_t base, size_t size, const char* pattern) {
    // Tokenise the IDA-style pattern by hand. std::istringstream would do the same
    // job, but it drags the iostream/locale machinery into a DLL that has to stay
    // free of surprises when it is manual-mapped into a foreign process.
    struct Byte { uint8_t val; bool wild; };
    std::vector<Byte> sig;

    for (const char* p = pattern; *p; ) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;

        if (*p == '?') {
            while (*p == '?') ++p;
            sig.push_back({0, true});
            continue;
        }

        int hi = hex_digit(*p);
        if (hi < 0) return 0;               // malformed pattern
        ++p;
        int lo = hex_digit(*p);
        uint8_t val;
        if (lo >= 0) { val = static_cast<uint8_t>(hi * 16 + lo); ++p; }
        else         { val = static_cast<uint8_t>(hi); }        // single-nibble token
        sig.push_back({val, false});
    }
    if (sig.empty() || sig.size() > size) return 0;

    const uint8_t* mem = reinterpret_cast<const uint8_t*>(base);
    for (size_t i = 0; i + sig.size() <= size; ++i) {
        bool match = true;
        for (size_t j = 0; j < sig.size(); ++j) {
            if (!sig[j].wild && mem[i + j] != sig[j].val) { match = false; break; }
        }
        if (match) return base + i;
    }
    return 0;
}

uintptr_t mem::pattern_scan_module(const char* module, const char* pattern) {
    MODULEINFO info{};
    HMODULE hMod = GetModuleHandleA(module);
    if (!hMod) return 0;
    if (!GetModuleInformation(GetCurrentProcess(), hMod, &info, sizeof(info))) return 0;
    return pattern_scan(reinterpret_cast<uintptr_t>(info.lpBaseOfDll), info.SizeOfImage, pattern);
}

uintptr_t mem::rip_relative(uintptr_t addr, int instr_offset, int instr_len) {
    int32_t rel = *reinterpret_cast<int32_t*>(addr + instr_offset);
    return addr + instr_len + rel;
}
