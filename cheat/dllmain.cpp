#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "hooks/d3d12_hook.h"
#include "features/config.h"
#include "utils/crash.h"

HINSTANCE                       g_hInst = nullptr;
static hook::d3d12::VtableHints g_hints{};
HANDLE                          g_logFile = INVALID_HANDLE_VALUE;

static void log_write(const char* msg) {
    if (g_logFile == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st; GetLocalTime(&st);
    char ts[24]; wsprintfA(ts, "[%02d:%02d:%02d.%03d] ",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    DWORD w;
    WriteFile(g_logFile, ts,  lstrlenA(ts),  &w, nullptr);
    WriteFile(g_logFile, msg, lstrlenA(msg), &w, nullptr);
}

static DWORD WINAPI main_thread(LPVOID param) {
    log_write("[thread] calling hook::d3d12::init\n");
    bool ok = hook::d3d12::init(static_cast<const hook::d3d12::VtableHints*>(param));
    log_write(ok ? "[thread] hook::d3d12::init succeeded\n"
                 : "[thread] hook::d3d12::init FAILED\n");
    features::config::load();
    log_write("[thread] config loaded\n");

    log_write("[thread] entering key loop\n");
    while (!(GetAsyncKeyState(VK_END) & 1))
        Sleep(50);

    log_write("[thread] END pressed, shutting down\n");
    features::config::save();
    log_write("[thread] config saved\n");
    crash::uninstall();
    hook::d3d12::shutdown();
    CloseHandle(g_logFile);
    g_logFile = INVALID_HANDLE_VALUE;
    FreeLibraryAndExitThread(g_hInst, 0);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = hInst;
        DisableThreadLibraryCalls(hInst);

        // Open log in %TEMP% using pure WinAPI — no CRT fopen required.
        char logPath[MAX_PATH];
        DWORD len = GetTempPathA(MAX_PATH, logPath);
        lstrcpyA(logPath + len, "a9cheat_debug.txt");
        g_logFile = CreateFileA(logPath, GENERIC_WRITE, FILE_SHARE_READ,
                                nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        log_write("[dllmain] attached\n");
        crash::install();
        log_write("[dllmain] crash handler installed\n");

        // reserved != nullptr when manual-mapped by a9inject: points to VtableHints.
        // Copy into a DLL-lifetime static so the injector can free its allocation
        // immediately after DllMainCRTStartup returns.
        void* hints_param = nullptr;
        if (reserved) {
            g_hints     = *static_cast<hook::d3d12::VtableHints*>(reserved);
            hints_param = &g_hints;
            log_write("[dllmain] vtable hints provided\n");
        } else {
            log_write("[dllmain] no vtable hints, will fall back\n");
        }
        CreateThread(nullptr, 0, main_thread, hints_param, 0, nullptr);
    }
    return TRUE;
}
