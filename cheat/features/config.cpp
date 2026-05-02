#include "config.h"
#include "speedhack.h"
#include "esp.h"
#include "menu.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

extern HANDLE   g_logFile;
extern HINSTANCE g_hInst;

static void cfg_log(const char* fmt, ...) {
    if (g_logFile == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st; GetLocalTime(&st);
    char ts[24]; wsprintfA(ts, "[%02d:%02d:%02d.%03d] ",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    char buf[256];
    va_list ap; va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    DWORD w;
    WriteFile(g_logFile, ts,  lstrlenA(ts),  &w, nullptr);
    WriteFile(g_logFile, buf, lstrlenA(buf), &w, nullptr);
}

static void cfg_path(char* out, DWORD size) {
    GetModuleFileNameA(g_hInst, out, size);
    char* slash = strrchr(out, '\\');
    if (slash) lstrcpyA(slash + 1, "a9tool_settings.ini");
    else       lstrcpyA(out, "a9tool_settings.ini");
}

void features::config::load() {
    char path[MAX_PATH];
    cfg_path(path, MAX_PATH);
    cfg_log("[config] load: %s\n", path);

    FILE* f = fopen(path, "r");
    if (!f) {
        cfg_log("[config] load: fopen failed (errno %d)\n", errno);
        return;
    }

    int count = 0;
    char key[64], val[64];
    while (fscanf(f, " %63[^=]=%63s", key, val) == 2) {
        ++count;
        if      (!strcmp(key, "speedhack_enabled"))    features::speedhack::enabled    = val[0] != '0';
        else if (!strcmp(key, "speedhack_multiplier")) sscanf(val, "%f", &features::speedhack::multiplier);
        else if (!strcmp(key, "nitro_enabled"))        features::nitro::enabled        = val[0] != '0';
        else if (!strcmp(key, "invuln_enabled"))       features::invuln::enabled       = val[0] != '0';
        else if (!strcmp(key, "tokens_enabled"))       features::tokens::enabled       = val[0] != '0';
        else if (!strcmp(key, "tokens_fixed_value"))   sscanf(val, "%d", &features::tokens::fixed_value);
        else if (!strcmp(key, "esp_enabled"))          features::esp::enabled          = val[0] != '0';
        else if (!strcmp(key, "show_fps"))             features::menu::show_fps        = val[0] != '0';
    }
    fclose(f);
    cfg_log("[config] load: read %d keys\n", count);
}

void features::config::save() {
    char path[MAX_PATH];
    cfg_path(path, MAX_PATH);
    cfg_log("[config] save: %s\n", path);

    FILE* f = fopen(path, "w");
    if (!f) {
        cfg_log("[config] save: fopen failed (errno %d)\n", errno);
        return;
    }

    fprintf(f, "speedhack_enabled=%d\n",    (int)features::speedhack::enabled);
    fprintf(f, "speedhack_multiplier=%f\n", features::speedhack::multiplier);
    fprintf(f, "nitro_enabled=%d\n",        (int)features::nitro::enabled);
    fprintf(f, "invuln_enabled=%d\n",       (int)features::invuln::enabled);
    fprintf(f, "tokens_enabled=%d\n",       (int)features::tokens::enabled);
    fprintf(f, "tokens_fixed_value=%d\n",   features::tokens::fixed_value);
    fprintf(f, "esp_enabled=%d\n",          (int)features::esp::enabled);
    fprintf(f, "show_fps=%d\n",             (int)features::menu::show_fps);
    fclose(f);
    cfg_log("[config] save: ok\n");
}
