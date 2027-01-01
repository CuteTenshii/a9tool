#include "memory.h"
#include <psapi.h>
#include <cstdlib>
#include <vector>

uintptr_t mem::module_base(const char* module_name) {
    return reinterpret_cast<uintptr_t>(GetModuleHandleA(module_name));
}

namespace {

IMAGE_NT_HEADERS64* nt_headers(uintptr_t base) {
    if (!base) return nullptr;
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    return nt;
}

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

bool mem::image_info(uintptr_t base, ImageInfo& out) {
    IMAGE_NT_HEADERS64* nt = nt_headers(base);
    if (!nt) return false;
    out.size_of_image = nt->OptionalHeader.SizeOfImage;
    out.timestamp     = nt->FileHeader.TimeDateStamp;
    return true;
}

bool mem::is_executable_address(uintptr_t base, uintptr_t addr) {
    IMAGE_NT_HEADERS64* nt = nt_headers(base);
    if (!nt || addr < base) return false;

    uintptr_t rva = addr - base;
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        DWORD size = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (rva >= sec->VirtualAddress && rva < sec->VirtualAddress + size)
            return (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
    }
    return false;
}

bool mem::safe_read(uintptr_t addr, void* out, size_t len) {
    if (addr < 0x10000 || addr > 0x7FFFFFFFFFFFULL) return false;
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(addr),
                             out, len, &got) && got == len;
}

bool mem::has_methods(const void* object, uintptr_t base, std::initializer_list<uintptr_t> slots) {
    uintptr_t vtable = 0;
    if (!object || !safe_read(reinterpret_cast<uintptr_t>(object), &vtable, sizeof(vtable)))
        return false;
    for (const uintptr_t slot : slots) {
        uintptr_t method = 0;
        if (!safe_read(vtable + slot, &method, sizeof(method)) ||
            !is_executable_address(base, method))
            return false;
    }
    return true;
}

bool mem::read_range(uintptr_t vector, uintptr_t stride, uintptr_t max_count, Range& range) {
    return safe_read(vector, &range, sizeof(range)) && range.end >= range.begin &&
           (range.end - range.begin) % stride == 0 &&
           (range.end - range.begin) / stride <= max_count;
}

std::string mem::read_string(uintptr_t addr, size_t max_length) {
    std::string text;
    char        c = 0;
    while (text.size() < max_length && safe_read(addr + text.size(), &c, sizeof(c)) && c)
        text.push_back(c);
    return text;
}

uintptr_t mem::rip_relative(uintptr_t addr, int instr_offset, int instr_len) {
    int32_t rel = *reinterpret_cast<int32_t*>(addr + instr_offset);
    return addr + instr_len + rel;
}
