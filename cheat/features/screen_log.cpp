#include "screen_log.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/log.h"
#include <cstring>

namespace {

using MakePath_t = void*(*)(void* out, const char* path);

MakePath_t o_make_path = nullptr;

// Widgets inside a screen come from "..._TEMPLATES/" folders and would flood the log.
bool is_screen(const char* path) {
    return path && strncmp(path, "/A24_", 5) == 0 && !strstr(path, "TEMPLATES/");
}

void* hk_make_path(void* out, const char* path) {
    hookguard::Scope guard;
    if (is_screen(path)) logger::write("[screen] %s\n", path);
    return o_make_path(out, path);
}

} // namespace

void features::screen_log::install_hook(uintptr_t base) {
    hook::create("make_layout_path", base, offsets::MAKE_LAYOUT_PATH_RVA, hk_make_path, &o_make_path);
}
