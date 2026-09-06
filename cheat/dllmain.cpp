#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "hooks/d3d12_hook.h"
#include "features/camera.h"
#include "features/scanner.h"
#include "features/config.h"
#include "utils/crash.h"
#include "utils/log.h"
#include "utils/unwind.h"

HINSTANCE                       g_hInst = nullptr;
static hook::d3d12::VtableHints g_hints{};

static DWORD WINAPI main_thread(LPVOID param) {
    logger::write("[thread] calling hook::d3d12::init\n");
    bool ok = hook::d3d12::init(static_cast<const hook::d3d12::VtableHints*>(param));
    logger::write(ok ? "[thread] hook::d3d12::init succeeded\n"
                     : "[thread] hook::d3d12::init FAILED\n");
    features::config::load();
    logger::write("[thread] config loaded\n");

    logger::write("[thread] entering key loop\n");
    while (!(GetAsyncKeyState(VK_END) & 1))
        Sleep(50);

    logger::write("[thread] END pressed, shutting down\n");
    features::camera::stop_scan();
    features::scanner::cancel();
    features::config::save();

    // Order matters: unhook first so no game thread can still be inside our code,
    // then drop the crash handler, and only close the log once nothing can log.
    hook::d3d12::shutdown();
    crash::uninstall();
    unwind::unregister();
    logger::write("[thread] shutdown complete\n");
    logger::shutdown();

    // Note: when a9inject manual-mapped us, g_hInst is not a loader module handle,
    // so FreeLibrary silently fails and the image stays resident — hooks are gone
    // and the thread exits, but the memory is not reclaimed until the game does.
    FreeLibraryAndExitThread(g_hInst, 0);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = hInst;
        DisableThreadLibraryCalls(hInst);

        logger::init("a9cheat_debug.txt");
        logger::write("[dllmain] attached\n");

        // A manual-mapped image is not in the loader list, so nothing has told the
        // OS unwinder where our .pdata is. Do that before anything can throw or fault.
        unwind::register_image(hInst);

        crash::install();
        logger::write("[dllmain] crash handler installed\n");

        // reserved != nullptr when manual-mapped by a9inject: points to VtableHints.
        // Copy into a DLL-lifetime static so the injector can free its allocation
        // immediately after DllMainCRTStartup returns.
        void* hints_param = nullptr;
        if (reserved) {
            g_hints     = *static_cast<hook::d3d12::VtableHints*>(reserved);
            hints_param = &g_hints;
            logger::write("[dllmain] vtable hints provided\n");
        } else {
            logger::write("[dllmain] no vtable hints, will fall back\n");
        }

        HANDLE t = CreateThread(nullptr, 0, main_thread, hints_param, 0, nullptr);
        if (t) CloseHandle(t);
        else   logger::write("[dllmain] CreateThread FAILED (%lu)\n", GetLastError());
    }
    return TRUE;
}
