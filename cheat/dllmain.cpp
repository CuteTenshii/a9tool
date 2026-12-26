#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "hooks/d3d12_hook.h"
#include "features/best_time.h"
#include "features/camera.h"
#include "features/scanner.h"
#include "features/config.h"
#include "features/features.h"
#include "features/notify.h"
#include "game/race.h"
#include "game/racer_state.h"
#include "utils/crash.h"
#include "utils/log.h"
#include "utils/unwind.h"

HINSTANCE                       g_hInst = nullptr;
static hook::d3d12::VtableHints g_hints{};

// One-instance marker. A manual-mapped image never appears in the loader
// list, so this named object is the only reliable way to tell that an
// instance is already live before mapping a second one on top of it.
static HANDLE g_active_marker = nullptr;

static void release_active_marker() {
    if (g_active_marker) {
        ReleaseMutex(g_active_marker);
        CloseHandle(g_active_marker);
        g_active_marker = nullptr;
    }
}

static DWORD WINAPI main_thread(LPVOID param) {
    // SymInitialize walks every loaded module; under the loader lock inside
    // DllMain that can deadlock a LoadLibrary injection. No hook exists yet, so
    // installing here loses no coverage.
    crash::install();
    logger::write("[thread] crash handler installed\n");

    // Load before the hooks exist: the render thread reads these flags, and
    // loading after init leaves a window where it reads half-written ones.
    features::config::load();
    features::best_time::load();
    logger::write("[thread] config loaded\n");

    logger::write("[thread] calling hook::d3d12::init\n");
    bool ok = hook::d3d12::init(static_cast<const hook::d3d12::VtableHints*>(param));
    logger::write(ok ? "[thread] hook::d3d12::init succeeded\n"
                     : "[thread] hook::d3d12::init FAILED\n");

    if (ok) {
        using features::notify::Kind;
        features::notify::push(Kind::Info, "a9tool injected",
                               "INSERT opens or closes the menu. END unloads.");
        if (!game::g_hooks_live)
            features::notify::push(Kind::Warning, "Race features are off", game::g_hook_status);
    }

    logger::write("[thread] entering key loop\n");
    while (!(GetAsyncKeyState(VK_END) & 1))
        Sleep(50);

    logger::write("[thread] END pressed, shutting down\n");
    features::camera::stop_scan();
    features::scanner::cancel();
    game::racer_state::cancel_deep_search();

    features::autopilot::release();
    bool drained = hook::d3d12::shutdown();
    features::claims::stop();
    if (!drained) {
        // A hook body is still running our code; freeing anything it can reach
        // (crash handler, log, the image itself) would crash under it. Hooks are
        // disabled, so this only ends the thread and everything stays resident.
        logger::write("[thread] shutdown incomplete - staying resident but inert\n");
        release_active_marker();
        return 0;
    }

    // The render thread is gone, so no worker can be started after this round
    // and the handle ownership above can no longer be raced.
    features::camera::stop_scan();
    features::scanner::cancel();
    game::racer_state::cancel_deep_search();
    features::config::save();

    // Order matters: unhook first so no game thread can still be inside our code,
    // then drop the crash handler, and only close the log once nothing can log.
    crash::uninstall();
    unwind::unregister();
    logger::write("[thread] shutdown complete\n");
    release_active_marker();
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

        // A second instance would stack a second set of MinHook patches on the
        // already-hooked functions. Refuse here - DllMain returning FALSE makes
        // the manual mapper abort and a LoadLibrary injector unload us again.
        HANDLE marker = CreateMutexA(nullptr, TRUE, "a9tool_a9cheat_active");
        DWORD markerErr = GetLastError();
        if (marker && markerErr == ERROR_ALREADY_EXISTS) {
            logger::write("[dllmain] already injected - refusing a second instance\n");
            CloseHandle(marker);
            return FALSE;
        }
        g_active_marker = marker;

        // A manual-mapped image is not in the loader list, so nothing has told the
        // OS unwinder where our .pdata is. Do that before anything can throw or fault.
        unwind::register_image(hInst);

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
