#pragma once
#include <windows.h>
#include <string>
#include <vector>

// How long wait_for_module callers give the game to load its modules.
constexpr DWORD kModuleWaitMs = 60000;

// 0 when no process runs this executable.
DWORD find_pid(const wchar_t* exe_name);

struct RemoteModule {
    HMODULE     base;
    std::string name;
};

std::vector<RemoteModule> list_modules(HANDLE proc);
HMODULE find_module(const std::vector<RemoteModule>& modules, const char* dll_name);

// Null (with the reason logged) if the target exits or the deadline passes.
HMODULE wait_for_module(HANDLE proc, const char* dll_name, ULONGLONG deadline);

// Wine and DXVK ship different dxgi.dll files under one name, and an offset taken
// from one points at arbitrary bytes in the other.
bool is_same_image(HMODULE local, HANDLE proc, HMODULE remote);

// Makes the target load a DLL the normal way.
bool remote_load(HANDLE proc, const char* dll_name);

// The module of this process that the address is in, or null.
HMODULE local_owner_of(const void* address);
