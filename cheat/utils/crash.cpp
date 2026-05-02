#define WIN32_LEAN_AND_MEAN
#include "crash.h"
#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#include <cstdio>
#include <cstring>

extern HANDLE g_logFile;

static void crash_log(const char* msg) {
    if (g_logFile == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st; GetLocalTime(&st);
    char ts[24]; wsprintfA(ts, "[%02d:%02d:%02d.%03d] ",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    DWORD w;
    WriteFile(g_logFile, ts,  lstrlenA(ts),  &w, nullptr);
    WriteFile(g_logFile, msg, lstrlenA(msg), &w, nullptr);
}

static const char* exception_name(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:    return "ACCESS_VIOLATION";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "ILLEGAL_INSTRUCTION";
    case EXCEPTION_STACK_OVERFLOW:      return "STACK_OVERFLOW";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:  return "INT_DIVIDE_BY_ZERO";
    case EXCEPTION_PRIV_INSTRUCTION:    return "PRIV_INSTRUCTION";
    case EXCEPTION_IN_PAGE_ERROR:       return "IN_PAGE_ERROR";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "ARRAY_BOUNDS_EXCEEDED";
    default:                            return "UNKNOWN";
    }
}

static void addr_to_module(uintptr_t addr, char* out, size_t outLen, uintptr_t* outOffset) {
    HMODULE hmod = nullptr;
    *outOffset = addr;
    lstrcpynA(out, "??", static_cast<int>(outLen));

    if (!GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(addr), &hmod) || !hmod)
        return;

    char path[MAX_PATH];
    if (!GetModuleFileNameA(hmod, path, MAX_PATH)) return;

    char* slash = strrchr(path, '\\');
    const char* name = slash ? slash + 1 : path;
    lstrcpynA(out, name, static_cast<int>(outLen));
    *outOffset = addr - reinterpret_cast<uintptr_t>(hmod);
}

static PVOID g_veh_handle = nullptr;

static LONG WINAPI veh_crash_handler(EXCEPTION_POINTERS* ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;

    // Only log genuine fatal exceptions — everything else (RPC errors, C++ throws,
    // OS signalling mechanisms, first-chance SEH from game internals) should pass
    // through silently.
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
    case EXCEPTION_NONCONTINUABLE_EXCEPTION:
        break;  // fall through to logging
    default:
        return EXCEPTION_CONTINUE_SEARCH;
    }

    char buf[512];
    snprintf(buf, sizeof(buf),
        "\n[crash] *** EXCEPTION %08lX (%s)  thread %lu ***\n",
        code, exception_name(code), GetCurrentThreadId());
    crash_log(buf);

    snprintf(buf, sizeof(buf), "[crash]   fault addr: %p\n",
             ep->ExceptionRecord->ExceptionAddress);
    crash_log(buf);

    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        snprintf(buf, sizeof(buf), "[crash]   AV %s address %p\n",
            ep->ExceptionRecord->ExceptionInformation[0] ? "writing to" : "reading from",
            reinterpret_cast<void*>(ep->ExceptionRecord->ExceptionInformation[1]));
        crash_log(buf);
    }

    // Register dump
    CONTEXT* c = ep->ContextRecord;
    snprintf(buf, sizeof(buf),
        "[crash]   RIP=%016llX  RSP=%016llX  RBP=%016llX\n"
        "[crash]   RAX=%016llX  RBX=%016llX  RCX=%016llX  RDX=%016llX\n",
        (unsigned long long)c->Rip, (unsigned long long)c->Rsp, (unsigned long long)c->Rbp,
        (unsigned long long)c->Rax, (unsigned long long)c->Rbx,
        (unsigned long long)c->Rcx, (unsigned long long)c->Rdx);
    crash_log(buf);

    // Stack walk — SymInitialize was called at install time
    CONTEXT ctx = *c;
    HANDLE proc   = GetCurrentProcess();
    HANDLE thread = GetCurrentThread();

    STACKFRAME64 sf{};
    sf.AddrPC.Offset    = ctx.Rip;
    sf.AddrPC.Mode      = AddrModeFlat;
    sf.AddrFrame.Offset = ctx.Rbp;
    sf.AddrFrame.Mode   = AddrModeFlat;
    sf.AddrStack.Offset = ctx.Rsp;
    sf.AddrStack.Mode   = AddrModeFlat;

    crash_log("[crash]   Stack trace:\n");
    for (int i = 0; i < 48; i++) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &sf, &ctx,
                         nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
            break;
        if (!sf.AddrPC.Offset) break;

        char modName[MAX_PATH];
        uintptr_t offset;
        addr_to_module(static_cast<uintptr_t>(sf.AddrPC.Offset), modName, sizeof(modName), &offset);

        snprintf(buf, sizeof(buf), "[crash]     #%-2d  %-40s + 0x%llx\n",
                 i, modName, static_cast<unsigned long long>(offset));
        crash_log(buf);
    }
    crash_log("[crash] *** end of trace ***\n\n");

    // Let Crashpad (or the default handler) proceed normally
    return EXCEPTION_CONTINUE_SEARCH;
}

void crash::install() {
    // Invade the process so DbgHelp loads module unwind tables — needed for
    // accurate x64 stack unwinding via StackWalk64.
    SymInitialize(GetCurrentProcess(), nullptr, TRUE);
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);
    g_veh_handle = AddVectoredExceptionHandler(1, veh_crash_handler);
}

void crash::uninstall() {
    if (g_veh_handle) {
        RemoveVectoredExceptionHandler(g_veh_handle);
        g_veh_handle = nullptr;
    }
    SymCleanup(GetCurrentProcess());
}
