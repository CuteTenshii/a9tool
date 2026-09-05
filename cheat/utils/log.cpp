#define WIN32_LEAN_AND_MEAN
#include "log.h"
#include <windows.h>
#include <cstdarg>
#include <cstdio>

namespace {
    HANDLE g_file = INVALID_HANDLE_VALUE;
}

void logger::init(const char* filename) {
    if (g_file != INVALID_HANDLE_VALUE) return;

    char path[MAX_PATH];
    DWORD len = GetTempPathA(MAX_PATH, path);
    // GetTempPathA returns 0 on failure, or the required size if the buffer is
    // too small — in both cases fall back to a bare relative filename.
    if (len == 0 || len >= MAX_PATH || len + lstrlenA(filename) >= MAX_PATH)
        len = 0;
    lstrcpynA(path + len, filename, static_cast<int>(MAX_PATH - len));

    // FILE_APPEND_DATA (without GENERIC_WRITE) makes each WriteFile atomic with
    // respect to the end of the file, which is what keeps concurrent writes from
    // the render thread, the race thread and the crash handler from interleaving.
    g_file = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void logger::shutdown() {
    HANDLE h = static_cast<HANDLE>(
        InterlockedExchangePointer(reinterpret_cast<void* volatile*>(&g_file),
                                   INVALID_HANDLE_VALUE));
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

bool logger::active() {
    return g_file != INVALID_HANDLE_VALUE;
}

void logger::write(const char* fmt, ...) {
    HANDLE h = g_file;
    if (h == INVALID_HANDLE_VALUE) return;

    char line[1024];
    SYSTEMTIME st; GetLocalTime(&st);
    int n = snprintf(line, sizeof(line), "[%02d:%02d:%02d.%03d] ",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    if (n < 0 || n >= static_cast<int>(sizeof(line))) return;

    va_list ap; va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof(line) - n, fmt, ap);
    va_end(ap);
    if (m < 0) return;
    // vsnprintf returns the length it *wanted* to write; clamp to what fit.
    int total = n + m;
    if (total >= static_cast<int>(sizeof(line))) total = sizeof(line) - 1;

    DWORD written;
    WriteFile(h, line, static_cast<DWORD>(total), &written, nullptr);
}
