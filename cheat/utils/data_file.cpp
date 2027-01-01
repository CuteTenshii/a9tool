#include "data_file.h"
#include <windows.h>
#include <cstring>

// A manual-mapped DLL has no path of its own, and the game's working directory
// changes with how it was launched, so neither can locate the file.
bool data_file::path(const char* name, char* out, size_t size) {
    const DWORD len = GetEnvironmentVariableA("LOCALAPPDATA", out, static_cast<DWORD>(size));
    if (len == 0 || len + 2 + strlen(name) > size) return false;
    out[len] = '\\';
    strcpy(out + len + 1, name);
    return true;
}
