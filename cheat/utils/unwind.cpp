#define WIN32_LEAN_AND_MEAN
#include "unwind.h"
#include "log.h"
#include <windows.h>
#include <cstdint>

namespace {

PRUNTIME_FUNCTION g_table = nullptr;
DWORD64           g_base  = 0;

bool known_to_loader(void* addr) {
    HMODULE h = nullptr;
    return GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              static_cast<LPCSTR>(addr), &h) && h != nullptr;
}

} // namespace

void unwind::register_image(void* image_base) {
    if (!image_base || g_table) return;

    if (known_to_loader(image_base)) {
        logger::write("[unwind] image is in the loader list, nothing to register\n");
        return;
    }

    auto* b   = static_cast<uint8_t*>(image_base);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(b);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;

    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(b + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (!dir.VirtualAddress || dir.Size < sizeof(RUNTIME_FUNCTION)) {
        logger::write("[unwind] image has no .pdata to register\n");
        return;
    }

    auto* table  = reinterpret_cast<PRUNTIME_FUNCTION>(b + dir.VirtualAddress);
    DWORD  count = dir.Size / sizeof(RUNTIME_FUNCTION);

    if (RtlAddFunctionTable(table, count, reinterpret_cast<DWORD64>(b))) {
        g_table = table;
        g_base  = reinterpret_cast<DWORD64>(b);
        logger::write("[unwind] registered %lu function table entries for %p\n", count, image_base);
    } else {
        logger::write("[unwind] RtlAddFunctionTable FAILED for %p\n", image_base);
    }
}

void unwind::unregister() {
    if (!g_table) return;
    RtlDeleteFunctionTable(g_table);
    logger::write("[unwind] function table for %p removed\n", reinterpret_cast<void*>(g_base));
    g_table = nullptr;
    g_base  = 0;
}
