#include "config.h"
#include "features.h"
#include "esp.h"
#include "menu.h"
#include "../utils/log.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern HINSTANCE g_hInst;

namespace {

// One table drives both load and save, so a new setting can never be persisted
// but not restored (or vice versa).
enum class Kind { Bool, Int, Float };

struct Entry {
    const char* key;
    Kind        kind;
    void*       ptr;
};

const Entry kEntries[] = {
    { "speedhack_enabled",    Kind::Bool,  &features::speedhack::enabled     },
    { "speedhack_multiplier", Kind::Float, &features::speedhack::multiplier  },
    { "nitro_enabled",        Kind::Bool,  &features::nitro::enabled         },
    { "invuln_enabled",       Kind::Bool,  &features::invuln::enabled        },
    { "tokens_enabled",       Kind::Bool,  &features::tokens::enabled        },
    { "tokens_fixed_value",   Kind::Int,   &features::tokens::fixed_value    },
    { "garage_enabled",       Kind::Bool,  &features::garage::enabled        },
    { "garage_level",         Kind::Int,   &features::garage::level          },
    { "esp_enabled",          Kind::Bool,  &features::esp::enabled           },
    { "esp_world_enabled",    Kind::Bool,  &features::esp::world_enabled     },
    { "esp_show_distance",    Kind::Bool,  &features::esp::show_distance     },
    { "show_fps",             Kind::Bool,  &features::menu::show_fps         },
};

// Settings live next to the DLL. Falls back to the working directory if the
// module path can't be resolved (manual-mapped images have no path at all).
bool cfg_path(char* out, DWORD size) {
    DWORD len = GetModuleFileNameA(g_hInst, out, size);
    if (len == 0 || len >= size) {
        lstrcpynA(out, "a9tool_settings.ini", static_cast<int>(size));
        return true;
    }
    char* slash = strrchr(out, '\\');
    if (!slash) { lstrcpynA(out, "a9tool_settings.ini", static_cast<int>(size)); return true; }
    if (static_cast<DWORD>(slash + 1 - out) + sizeof("a9tool_settings.ini") > size) return false;
    lstrcpyA(slash + 1, "a9tool_settings.ini");
    return true;
}

char* trim(char* s) {
    while (*s == ' ' || *s == '\t') ++s;
    char* end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        *--end = '\0';
    return s;
}

void apply(const char* key, const char* val) {
    for (const Entry& e : kEntries) {
        if (strcmp(e.key, key) != 0) continue;
        switch (e.kind) {
        case Kind::Bool:  *static_cast<bool*>  (e.ptr) = (val[0] != '0' && val[0] != '\0'); break;
        case Kind::Int:   *static_cast<int32_t*>(e.ptr) = static_cast<int32_t>(strtol(val, nullptr, 10)); break;
        case Kind::Float: *static_cast<float*> (e.ptr) = strtof(val, nullptr); break;
        }
        return;
    }
    logger::write("[config] unknown key ignored: %s\n", key);
}

} // namespace

void features::config::load() {
    char path[MAX_PATH];
    if (!cfg_path(path, MAX_PATH)) { logger::write("[config] load: path too long\n"); return; }
    logger::write("[config] load: %s\n", path);

    FILE* f = fopen(path, "r");
    if (!f) {
        logger::write("[config] load: fopen failed (errno %d)\n", errno);
        return;
    }

    int count = 0;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        apply(trim(line), trim(eq + 1));
        ++count;
    }
    fclose(f);
    logger::write("[config] load: read %d keys\n", count);

    // Clamp anything a hand-edited file could have put out of range.
    if (features::speedhack::multiplier < features::speedhack::MIN_MULTIPLIER)
        features::speedhack::multiplier = features::speedhack::MIN_MULTIPLIER;
    if (features::speedhack::multiplier > features::speedhack::MAX_MULTIPLIER)
        features::speedhack::multiplier = features::speedhack::MAX_MULTIPLIER;
    if (features::tokens::fixed_value < 0)       features::tokens::fixed_value   = 0;
    features::garage::clamp_level();
}

namespace {
    volatile LONG s_dirty     = 0;
    ULONGLONG     s_last_save = 0;
    constexpr ULONGLONG kSaveIntervalMs = 3000;
}

void features::config::mark_dirty() {
    InterlockedExchange(&s_dirty, 1);
}

void features::config::flush_if_dirty() {
    if (!InterlockedCompareExchange(&s_dirty, 0, 0)) return;

    ULONGLONG now = GetTickCount64();
    if (s_last_save && now - s_last_save < kSaveIntervalMs) return;

    // Clear first: a change made while we are writing should re-arm the flag
    // rather than be swallowed by this save.
    InterlockedExchange(&s_dirty, 0);
    s_last_save = now;
    save();
}

void features::config::save() {
    char path[MAX_PATH];
    if (!cfg_path(path, MAX_PATH)) { logger::write("[config] save: path too long\n"); return; }
    logger::write("[config] save: %s\n", path);

    FILE* f = fopen(path, "w");
    if (!f) {
        logger::write("[config] save: fopen failed (errno %d)\n", errno);
        return;
    }

    for (const Entry& e : kEntries) {
        switch (e.kind) {
        case Kind::Bool:  fprintf(f, "%s=%d\n", e.key, *static_cast<bool*>   (e.ptr) ? 1 : 0); break;
        case Kind::Int:   fprintf(f, "%s=%d\n", e.key, *static_cast<int32_t*>(e.ptr));         break;
        case Kind::Float: fprintf(f, "%s=%g\n", e.key, *static_cast<float*>  (e.ptr));         break;
        }
    }
    fclose(f);
    logger::write("[config] save: ok\n");
}
