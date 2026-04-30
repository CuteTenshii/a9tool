#include "memory.h"
#include <psapi.h>
#include <cctype>
#include <vector>
#include <sstream>

uintptr_t mem::module_base(const char* module_name) {
    return reinterpret_cast<uintptr_t>(GetModuleHandleA(module_name));
}

// Parse one byte token from an IDA-style pattern string.
// Returns -1 for wildcard "??" or "?", otherwise the byte value.
static int parse_token(const char* tok) {
    if (tok[0] == '?' ) return -1;
    return static_cast<int>(strtol(tok, nullptr, 16));
}

uintptr_t mem::pattern_scan(uintptr_t base, size_t size, const char* pattern) {
    // Tokenise the pattern string into (value, wildcard) pairs
    struct Byte { uint8_t val; bool wild; };
    std::vector<Byte> sig;

    std::istringstream ss(pattern);
    std::string tok;
    while (ss >> tok) {
        bool wild = (tok.find('?') != std::string::npos);
        uint8_t val = wild ? 0 : static_cast<uint8_t>(strtol(tok.c_str(), nullptr, 16));
        sig.push_back({val, wild});
    }
    if (sig.empty()) return 0;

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
    GetModuleInformation(GetCurrentProcess(), hMod, &info, sizeof(info));
    return pattern_scan(reinterpret_cast<uintptr_t>(info.lpBaseOfDll), info.SizeOfImage, pattern);
}

uintptr_t mem::rip_relative(uintptr_t addr, int instr_offset, int instr_len) {
    int32_t rel = *reinterpret_cast<int32_t*>(addr + instr_offset);
    return addr + instr_len + rel;
}
