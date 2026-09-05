#pragma once

// Single logging facility for the injected DLL.
//
// Every writer formats with vsnprintf (bounds-checked, supports %p/%f) and emits
// one WriteFile per line. The file is opened with FILE_APPEND_DATA, so the kernel
// serialises writes at end-of-file — no lock is needed and the crash handler can
// log safely from inside a VEH without risking a deadlock.
namespace logger {

    // Creates/truncates %TEMP%\<filename>. Safe to call once from DllMain.
    void init(const char* filename);
    void shutdown();
    bool active();

    void write(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

} // namespace logger
