#pragma once

// Mirrors what ilog prints to a9inject_log.txt in the working directory: Proton gives console
// apps a window of their own, which may be gone before anyone can read it.
void open_log();

void ilog(const wchar_t* fmt, ...);
