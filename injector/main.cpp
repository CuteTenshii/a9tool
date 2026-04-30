#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <string>

static DWORD find_pid(const wchar_t* exe_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W entry{ sizeof(entry) };
    DWORD pid = 0;

    if (Process32FirstW(snap, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, exe_name) == 0) {
                pid = entry.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &entry));
    }

    CloseHandle(snap);
    return pid;
}

static bool inject(DWORD pid, const wchar_t* dll_path) {
    HANDLE proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!proc) {
        wprintf(L"[-] OpenProcess failed: %lu\n", GetLastError());
        return false;
    }

    size_t pathBytes = (wcslen(dll_path) + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, pathBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        wprintf(L"[-] VirtualAllocEx failed: %lu\n", GetLastError());
        CloseHandle(proc);
        return false;
    }

    if (!WriteProcessMemory(proc, remote, dll_path, pathBytes, nullptr)) {
        wprintf(L"[-] WriteProcessMemory failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return false;
    }

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    auto loadLib     = reinterpret_cast<LPTHREAD_START_ROUTINE>(
                           GetProcAddress(kernel32, "LoadLibraryW"));

    HANDLE thread = CreateRemoteThread(proc, nullptr, 0, loadLib, remote, 0, nullptr);
    if (!thread) {
        wprintf(L"[-] CreateRemoteThread failed: %lu\n", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return false;
    }

    WaitForSingleObject(thread, 8000);

    // Retrieve LoadLibraryW return value to detect load failure
    DWORD exitCode = 0;
    GetExitCodeThread(thread, &exitCode);

    CloseHandle(thread);
    VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);

    if (!exitCode) {
        wprintf(L"[-] LoadLibraryW returned NULL inside target (DLL load failed)\n");
        return false;
    }

    return true;
}

int wmain(int argc, wchar_t* argv[]) {
    // Usage: a9inject.exe [game.exe] [path\to\a9cheat.dll]
    const wchar_t* exeName  = (argc > 1) ? argv[1] : L"game.exe";   // TODO: set your game's exe name
    const wchar_t* dllPath  = (argc > 2) ? argv[2] : L"a9cheat.dll";

    wchar_t fullDllPath[MAX_PATH];
    if (!GetFullPathNameW(dllPath, MAX_PATH, fullDllPath, nullptr)) {
        wprintf(L"[-] Could not resolve DLL path\n");
        return 1;
    }

    wprintf(L"[*] Looking for process: %s\n", exeName);
    DWORD pid = 0;
    for (int attempts = 0; attempts < 30 && !pid; attempts++) {
        pid = find_pid(exeName);
        if (!pid) Sleep(1000);
    }

    if (!pid) {
        wprintf(L"[-] Process not found after 30 seconds\n");
        return 1;
    }

    wprintf(L"[+] Found PID: %lu\n", pid);
    wprintf(L"[*] Injecting: %s\n", fullDllPath);

    if (!inject(pid, fullDllPath)) return 1;

    wprintf(L"[+] Injected successfully\n");
    return 0;
}
