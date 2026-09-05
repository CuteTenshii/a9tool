#define WIN32_LEAN_AND_MEAN
#include "crash.h"
#include "log.h"
#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#include <cstdio>
#include <cstring>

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

// Writes one minidump per session next to the log. A text stack walk needs the
// unwinder to cooperate; a dump can be opened later in a debugger with the real
// registers, stack and loaded module list, which is the difference between
// guessing at a fault and actually finding it.
static void write_minidump(EXCEPTION_POINTERS* ep) {
    static LONG s_written = 0;
    if (InterlockedCompareExchange(&s_written, 1, 0) != 0) return;

    char path[MAX_PATH];
    DWORD len = GetTempPathA(MAX_PATH, path);
    if (len == 0 || len >= MAX_PATH - 48) len = 0;
    wsprintfA(path + len, "a9cheat_crash_%lu.dmp", GetCurrentProcessId());

    HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        logger::write("[crash]   minidump: CreateFile failed (%lu)\n", GetLastError());
        return;
    }

    MINIDUMP_EXCEPTION_INFORMATION mei{};
    mei.ThreadId          = GetCurrentThreadId();
    mei.ExceptionPointers = ep;
    mei.ClientPointers    = FALSE;

    auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo |
                                           MiniDumpWithIndirectlyReferencedMemory |
                                           MiniDumpWithUnloadedModules);

    BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
                                f, type, &mei, nullptr, nullptr);
    CloseHandle(f);
    logger::write(ok ? "[crash]   minidump written: %s\n"
                     : "[crash]   minidump FAILED: %s\n", path);
}

static PVOID            g_veh_handle = nullptr;
static CRITICAL_SECTION g_walk_lock;
static bool             g_walk_lock_ready = false;
static LONG             g_in_handler = 0;   // recursion guard
static LONG             g_reports    = 0;   // hard cap on reports per session

// Some faults repeat every frame; past this many reports the handler goes quiet
// rather than growing the log without bound.
static constexpr LONG kMaxReports = 16;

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

    if (InterlockedIncrement(&g_reports) > kMaxReports) return EXCEPTION_CONTINUE_SEARCH;

    // A fault raised *inside* this handler (DbgHelp walking a corrupt stack is the
    // usual culprit) would otherwise recurse until the stack is gone.
    if (InterlockedCompareExchange(&g_in_handler, 1, 0) != 0)
        return EXCEPTION_CONTINUE_SEARCH;

    logger::write("\n[crash] *** EXCEPTION %08lX (%s)  thread %lu ***\n",
                  code, exception_name(code), GetCurrentThreadId());
    logger::write("[crash]   fault addr: %p\n", ep->ExceptionRecord->ExceptionAddress);

    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        logger::write("[crash]   AV %s address %p\n",
            ep->ExceptionRecord->ExceptionInformation[0] ? "writing to" : "reading from",
            reinterpret_cast<void*>(ep->ExceptionRecord->ExceptionInformation[1]));
    }

    // Register dump
    CONTEXT* c = ep->ContextRecord;
    logger::write("[crash]   RIP=%016llX  RSP=%016llX  RBP=%016llX\n",
        (unsigned long long)c->Rip, (unsigned long long)c->Rsp, (unsigned long long)c->Rbp);
    logger::write("[crash]   RAX=%016llX  RBX=%016llX  RCX=%016llX  RDX=%016llX\n",
        (unsigned long long)c->Rax, (unsigned long long)c->Rbx,
        (unsigned long long)c->Rcx, (unsigned long long)c->Rdx);

    // Stack walk — SymInitialize was called at install time. The DbgHelp API is
    // single-threaded, so two threads faulting at once must not walk concurrently.
    if (g_walk_lock_ready) EnterCriticalSection(&g_walk_lock);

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

    logger::write("[crash]   Stack trace:\n");
    for (int i = 0; i < 48; i++) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &sf, &ctx,
                         nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
            break;
        if (!sf.AddrPC.Offset) break;

        char modName[MAX_PATH];
        uintptr_t offset;
        addr_to_module(static_cast<uintptr_t>(sf.AddrPC.Offset), modName, sizeof(modName), &offset);

        logger::write("[crash]     #%-2d  %-40s + 0x%llx\n",
                      i, modName, static_cast<unsigned long long>(offset));
    }
    logger::write("[crash] *** end of trace ***\n\n");

    write_minidump(ep);

    if (g_walk_lock_ready) LeaveCriticalSection(&g_walk_lock);
    InterlockedExchange(&g_in_handler, 0);

    // Let Crashpad (or the default handler) proceed normally
    return EXCEPTION_CONTINUE_SEARCH;
}

void crash::install() {
    InitializeCriticalSection(&g_walk_lock);
    g_walk_lock_ready = true;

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

    if (g_walk_lock_ready) {
        g_walk_lock_ready = false;
        DeleteCriticalSection(&g_walk_lock);
    }
}
