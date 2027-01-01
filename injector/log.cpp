#include "log.h"
#include <cstdarg>
#include <cstdio>

static FILE* s_log = nullptr;

void open_log() {
    // Unbuffered wide output costs one console write per character; ilog flushes each call.
    setvbuf(stdout, nullptr, _IOFBF, 4096);
    s_log = _wfopen(L"a9inject_log.txt", L"w");
}

void ilog(const wchar_t* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfwprintf(stdout, fmt, ap);
    va_end(ap);
    fflush(stdout);
    if (s_log) {
        va_start(ap, fmt);
        vfwprintf(s_log, fmt, ap);
        va_end(ap);
        fflush(s_log);
    }
}
