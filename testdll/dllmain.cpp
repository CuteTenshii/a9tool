#define WIN32_LEAN_AND_MEAN
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH)
        MessageBoxA(nullptr, "Injected!", "a9tool test", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
    return TRUE;
}
