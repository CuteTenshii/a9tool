#include "log.h"
#include "manual_map.h"
#include "process.h"
#include "vtable_hints.h"
#include <windows.h>
#include <cwchar>

static constexpr DWORD kProcessWaitMs = 30000;

// Turns this process's addresses into the target's, once it has loaded their modules. Each
// implementation can live in any module: d3d12.dll forwards into d3d12core.dll.
static bool rebase_hints(HANDLE proc, VtableHints& hints, ULONGLONG deadline) {
    struct { void** target; const char* what; } fixups[] = {
        { &hints.present,         "Present" },
        { &hints.resize_buffers,  "ResizeBuffers" },
        { &hints.exec_cmd_lists,  "ExecuteCommandLists" },
    };
    for (auto& f : fixups) {
        HMODULE local = local_owner_of(*f.target);
        if (!local) {
            ilog(L"[vtable] %-18hs: no local module owns %p - passing as-is\n",
                 f.what, *f.target);
            continue;
        }
        char path[MAX_PATH];
        DWORD n = GetModuleFileNameA(local, path, sizeof(path));
        const char* base = "?";
        if (n && n < sizeof(path)) {
            base = path;
            for (DWORD i = 0; i < n; i++)
                if (path[i] == '\\') base = path + i + 1;
        }
        HMODULE remote = wait_for_module(proc, base, deadline);
        if (!remote) return false;
        if (!is_same_image(local, proc, remote)) {
            ilog(L"[-] The injector and the game loaded different %hs files, so the "
                 L"overlay addresses would be wrong\n", base);
            return false;
        }
        void* was = *f.target;
        *f.target = reinterpret_cast<BYTE*>(was) - reinterpret_cast<BYTE*>(local)
                  + reinterpret_cast<BYTE*>(remote);
        ilog(L"[vtable] %-18hs via %-18hs %p -> %p\n", f.what, base, was, *f.target);
    }
    return true;
}

int wmain(int argc, wchar_t* argv[]) {
    open_log();

    // Discovery-only mode: runs the vtable walk and exits without touching the
    // game. Used to diagnose the adapter chain under Proton without injecting.
    if (argc >= 2 && wcscmp(argv[1], L"--probe") == 0) {
        ilog(L"[*] Probe mode: vtable discovery only, no injection.\n");
        VtableHints hints{};
        bool ok = find_vtable_hints(&hints);
        ilog(ok ? L"[+] Probe: vtable targets found\n"
                : L"[-] Probe: vtable discovery failed\n");
        return ok ? 0 : 1;
    }

    if (argc < 3) {
        ilog(L"Usage: a9inject.exe <game.exe> <a9cheat.dll>\n");
        return 1;
    }

    const wchar_t* exeName = argv[1];
    const wchar_t* dllPath = argv[2];

    wchar_t fullDll[MAX_PATH];
    GetFullPathNameW(dllPath, MAX_PATH, fullDll, nullptr);
    ilog(L"[*] Target exe : %ls\n", exeName);
    ilog(L"[*] DLL path   : %ls\n", fullDll);

    // Check the DLL exists before wasting time waiting for the game
    if (GetFileAttributesW(fullDll) == INVALID_FILE_ATTRIBUTES) {
        ilog(L"[-] DLL not found: %ls\n", fullDll);
        return 1;
    }

    ilog(L"[*] Waiting for process (up to %lu s)...\n", kProcessWaitMs / 1000);
    DWORD pid = 0;
    const ULONGLONG processDeadline = GetTickCount64() + kProcessWaitMs;
    while (!(pid = find_pid(exeName)) && GetTickCount64() < processDeadline)
        Sleep(100);
    ilog(L"\n");
    if (!pid) { ilog(L"[-] Process not found: %ls\n", exeName); return 1; }
    ilog(L"[+] Found PID: %lu\n", pid);

    HANDLE proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!proc) {
        DWORD err = GetLastError();
        ilog(L"[-] OpenProcess failed: %lu", err);
        if (err == ERROR_ACCESS_DENIED)
            ilog(L" (access denied --try running as Administrator)");
        ilog(L"\n");
        return 1;
    }
    ilog(L"[+] Process handle: %p\n", proc);

    // A live instance keeps this marker; a manual-mapped image never shows up
    // in EnumProcessModules, so the named object is the reliable tell.
    HANDLE marker = OpenMutexA(MUTEX_ALL_ACCESS, FALSE, "a9tool_a9cheat_active");
    if (marker) {
        CloseHandle(marker);
        ilog(L"[-] a9cheat is already running in the target - press END in-game "
             L"(or restart it) before injecting again\n");
        CloseHandle(proc);
        return 1;
    }

    ilog(L"[*] Running vtable pre-discovery in injector process...\n");
    VtableHints hints{};
    bool hasHints = find_vtable_hints(&hints);
    ilog(hasHints ? L"[+] Vtable hints ready\n" : L"[!] Vtable discovery failed --DLL will fall back to in-process\n");

    const ULONGLONG deadline = GetTickCount64() + kModuleWaitMs;
    const bool ready = hasHints ? rebase_hints(proc, hints, deadline)
                                : wait_for_module(proc, "dxgi.dll", deadline) &&
                                  wait_for_module(proc, "d3d12.dll", deadline);
    if (!ready) {
        ilog(L"[-] Injection failed\n");
        CloseHandle(proc);
        return 1;
    }

    ilog(L"[*] Manual-mapping DLL...\n");
    bool ok = manual_map(proc, fullDll, hasHints ? &hints : nullptr);
    // An exiting process denies allocations (error 5) before its handle signals.
    if (!ok && WaitForSingleObject(proc, 3000) == WAIT_OBJECT_0)
        ilog(L"[-] The game process exited during injection\n");
    CloseHandle(proc);

    if (!ok) { ilog(L"[-] Injection failed\n"); return 1; }
    ilog(L"[+] Done --DLL is running in %ls\n", exeName);
    return 0;
}
