#include "process.h"
#include "log.h"
#include <tlhelp32.h>
#include <psapi.h>
#include <algorithm>
#include <cstring>
#include <cwchar>

DWORD find_pid(const wchar_t* exe_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    DWORD pid = 0;
    if (Process32FirstW(snap, &e))
        do { if (!_wcsicmp(e.szExeFile, exe_name)) { pid = e.th32ProcessID; break; } }
        while (Process32NextW(snap, &e));
    CloseHandle(snap);
    return pid;
}

std::vector<RemoteModule> list_modules(HANDLE proc) {
    HMODULE mods[1024];
    DWORD needed = 0;
    std::vector<RemoteModule> out;
    if (!EnumProcessModules(proc, mods, sizeof(mods), &needed)) return out;
    const DWORD count = std::min<DWORD>(needed / sizeof(HMODULE), ARRAYSIZE(mods));
    out.reserve(count);
    char name[MAX_PATH];
    for (DWORD i = 0; i < count; i++)
        if (GetModuleBaseNameA(proc, mods[i], name, sizeof(name)))
            out.push_back({ mods[i], name });
    return out;
}

HMODULE find_module(const std::vector<RemoteModule>& modules, const char* dll_name) {
    for (const RemoteModule& m : modules)
        if (!_stricmp(m.name.c_str(), dll_name)) return m.base;
    return nullptr;
}

static bool read_nt_headers(HANDLE proc, HMODULE mod, IMAGE_NT_HEADERS64& out) {
    auto* base = reinterpret_cast<const BYTE*>(mod);
    IMAGE_DOS_HEADER dos{};
    return ReadProcessMemory(proc, base, &dos, sizeof(dos), nullptr) &&
           dos.e_magic == IMAGE_DOS_SIGNATURE &&
           ReadProcessMemory(proc, base + dos.e_lfanew, &out, sizeof(out), nullptr) &&
           out.Signature == IMAGE_NT_SIGNATURE;
}

bool is_same_image(HMODULE local, HANDLE proc, HMODULE remote) {
    IMAGE_NT_HEADERS64 ours{}, theirs{};
    return read_nt_headers(GetCurrentProcess(), local, ours) &&
           read_nt_headers(proc, remote, theirs) &&
           ours.FileHeader.TimeDateStamp == theirs.FileHeader.TimeDateStamp &&
           ours.OptionalHeader.SizeOfImage == theirs.OptionalHeader.SizeOfImage &&
           ours.OptionalHeader.AddressOfEntryPoint == theirs.OptionalHeader.AddressOfEntryPoint;
}

HMODULE wait_for_module(HANDLE proc, const char* dll_name, ULONGLONG deadline) {
    bool announced = false;
    for (;;) {
        if (HMODULE mod = find_module(list_modules(proc), dll_name)) return mod;
        if (!announced) {
            ilog(L"[*] Waiting for the game to load %hs...\n", dll_name);
            announced = true;
        }
        if (WaitForSingleObject(proc, 250) == WAIT_OBJECT_0) {
            ilog(L"[-] The game exited before loading %hs\n", dll_name);
            return nullptr;
        }
        if (GetTickCount64() >= deadline) {
            ilog(L"[-] The game did not load %hs within %lu s\n", dll_name, kModuleWaitMs / 1000);
            return nullptr;
        }
    }
}

bool remote_load(HANDLE proc, const char* dll_name) {
    size_t len = strlen(dll_name) + 1;
    void* rem = VirtualAllocEx(proc, nullptr, len, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!rem) return false;
    WriteProcessMemory(proc, rem, dll_name, len, nullptr);
    auto* loadLibA = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleA("kernel32.dll"), "LoadLibraryA"));
    HANDLE t = CreateRemoteThread(proc, nullptr, 0, loadLibA, rem, 0, nullptr);
    if (!t) { VirtualFreeEx(proc, rem, 0, MEM_RELEASE); return false; }
    WaitForSingleObject(t, 5000);
    DWORD code = 0;
    GetExitCodeThread(t, &code);
    CloseHandle(t);
    VirtualFreeEx(proc, rem, 0, MEM_RELEASE);
    return code != 0;
}

HMODULE local_owner_of(const void* address) {
    HMODULE owner = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       static_cast<LPCWSTR>(address), &owner);
    return owner;
}
