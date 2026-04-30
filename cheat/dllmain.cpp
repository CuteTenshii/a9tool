#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "hooks/d3d12_hook.h"

static DWORD WINAPI main_thread(LPVOID) {
    hook::d3d12::init();

    while (!(GetAsyncKeyState(VK_END) & 1))
        Sleep(50);

    hook::d3d12::shutdown();
    FreeLibraryAndExitThread(GetModuleHandleA("a9cheat.dll"), 0);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hInst);
        CreateThread(nullptr, 0, main_thread, nullptr, 0, nullptr);
    }
    return TRUE;
}
