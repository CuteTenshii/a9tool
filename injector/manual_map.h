#pragma once
#include "vtable_hints.h"
#include <windows.h>

// Maps the DLL into the target without LoadLibrary and runs its entry point. Hints are the
// target's own addresses, or null to have the DLL look for them itself. Logs why it failed.
bool manual_map(HANDLE proc, const wchar_t* dll_path, const VtableHints* hints);
