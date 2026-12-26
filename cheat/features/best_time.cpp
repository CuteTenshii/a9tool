#include "best_time.h"
#include "config.h"
#include "features.h"
#include "notify.h"
#include "../game/car.h"
#include "../game/daily_event.h"
#include "../game/race.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>

bool    features::best_time::restart_enabled = false;
int32_t features::best_time::max_restarts    = 10;

namespace {

constexpr char      kFileName[]    = "a9tool_best_times.ini";
constexpr char      kTypedMark[]   = "typed";
constexpr float     kMovingSpeed   = 2.0f;     // m/s: skips the countdown
// The clock starts once the car moves. The official time was 0.14 to 0.21 s ahead in five races.
constexpr int64_t   kStartLagUs    = 100'000;
constexpr ULONGLONG kPauseRetryMs  = 500;
constexpr uint64_t  kPauseSettleMs = 500;
constexpr int32_t   kMaxTimeMs     = 3'600'000;
// The pause menu can be refused; the race then goes on at its own speed.
constexpr ULONGLONG kMaxPendingMs  = 3000;
constexpr ULONGLONG kWatchEveryMs  = 250;

struct Target {
    int32_t time_ms;
    bool    typed;
};

std::mutex                    s_mutex;
std::map<std::string, Target> s_targets;
std::string                   s_event;         // the last one opened or started
int32_t                       s_game_ms = 0;   // the game's own best time in it, 0 when unknown

std::atomic<int32_t> s_best_ms{0};        // of s_event, 0 when unknown
std::atomic<int32_t> s_restarts{0};

// Game thread only.
bool      s_racing      = false;
bool      s_moving      = false;
bool      s_too_slow    = false;
bool      s_restarting  = false;
int64_t   s_time_us     = 0;
ULONGLONG s_next_pause  = 0;
ULONGLONG s_too_slow_at = 0;
ULONGLONG s_next_watch  = 0;
bool      s_reported    = false;

void save_times() {
    char path[MAX_PATH];
    if (!features::config::file_path(kFileName, path, sizeof(path))) {
        logger::write("[best] save: LOCALAPPDATA is unusable\n");
        return;
    }
    FILE* f = fopen(path, "w");
    if (!f) {
        logger::write("[best] save: fopen failed (errno %d)\n", errno);
        return;
    }
    for (const auto& [event, target] : s_targets)
        fprintf(f, "%s=%d%s%s\n", event.c_str(), target.time_ms, target.typed ? " " : "",
                target.typed ? kTypedMark : "");
    fclose(f);
}

// Empty when the name cannot be read.
std::string daily_event_key(const void* event_id) {
    constexpr uint32_t kMaxLength = 128;
    struct {
        uintptr_t name;
        int32_t   number;
        bool      has_number;
    } id{};
    uint32_t length = 0;
    char     text[kMaxLength];
    if (!mem::safe_read(reinterpret_cast<uintptr_t>(event_id), &id, sizeof(id)) || !id.name ||
        !mem::safe_read(id.name + offsets::GAME_STRING_LENGTH, &length, sizeof(length)) ||
        length == 0 || length > kMaxLength ||
        !mem::safe_read(id.name + offsets::GAME_STRING_TEXT, text, length))
        return {};

    std::string key = "daily:";
    for (uint32_t i = 0; i < length; ++i)
        key += text[i] > ' ' && text[i] < 0x7f && text[i] != '=' ? text[i] : '_';
    if (id.has_number) key += ":" + std::to_string(id.number);
    return key;
}

// What the game shows as BEST TIME, 0 when there is none.
int32_t game_best_ms() {
    const int64_t time_us = game::daily_event::best_time_us(features::farm::event_hub());
    return time_us > 0 && time_us < int64_t{kMaxTimeMs} * 1000 ? static_cast<int32_t>(time_us / 1000)
                                                               : 0;
}

// Caller holds the mutex.
int32_t time_to_beat() {
    const auto known = s_targets.find(s_event);
    if (known == s_targets.end()) return s_game_ms;
    const Target& target = known->second;
    return target.typed || s_game_ms == 0 ? target.time_ms : std::min(target.time_ms, s_game_ms);
}

void starting(const std::string& event, int32_t game_ms) {
    s_racing     = true;
    s_moving     = false;
    s_too_slow   = false;
    s_time_us    = 0;

    std::lock_guard<std::mutex> lock(s_mutex);
    s_restarts   = s_restarting && event == s_event ? s_restarts + 1 : 0;
    s_restarting = false;
    // The event's screen may be out of reach during a restart.
    if (game_ms > 0 || event != s_event) s_game_ms = game_ms;
    s_event   = event;
    s_best_ms = time_to_beat();
    logger::write("[best] %s started: to beat=%d ms, the game's best=%d ms, restarts=%d\n",
                  event.empty() ? "unreadable event" : event.c_str(), s_best_ms.load(), s_game_ms,
                  s_restarts.load());
}

// Caller holds the mutex.
void store(int32_t time_ms, bool typed) {
    if (time_ms > 0)
        s_targets[s_event] = { time_ms, typed };
    else
        s_targets.erase(s_event);
    s_best_ms = time_to_beat();
    save_times();
}

// The menu shows the time to beat as soon as the event's screen is open, before any race.
void watch_open_event() {
    const ULONGLONG now = GetTickCount64();
    if (now < s_next_watch || game::race_running()) return;
    s_next_watch = now + kWatchEveryMs;
    const void* const id = game::daily_event::event_id(features::farm::event_hub());
    if (!id) return;
    const std::string event   = daily_event_key(id);
    const int32_t     game_ms = game_best_ms();

    std::lock_guard<std::mutex> lock(s_mutex);
    if (event.empty() || (event == s_event && (game_ms == 0 || game_ms == s_game_ms))) return;
    if (event != s_event) s_restarts = 0;
    s_event   = event;
    s_game_ms = game_ms;
    s_best_ms = time_to_beat();
    logger::write("[best] %s opened: to beat=%d ms, the game's best=%d ms\n", event.c_str(),
                  s_best_ms.load(), game_ms);
}

bool may_restart() {
    return features::best_time::restart_enabled && !features::farm::enabled() &&
           features::restart::ready() && s_restarts < features::best_time::max_restarts;
}

void confirm_restart(void* pause_screen) {
    char title[48], best[16], detail[48];
    features::best_time::format(s_best_ms, best, sizeof(best));
    snprintf(title, sizeof(title), "Restart %d of %d", s_restarts + 1,
             features::best_time::max_restarts);
    snprintf(detail, sizeof(detail), "Slower than %s", best);
    logger::write("[best] restarting at %.2f s, to beat=%d ms\n",
                  static_cast<double>(s_time_us) / 1e6, s_best_ms.load());

    s_racing     = false;
    s_too_slow   = false;
    s_restarting = true;
    features::notify::push(features::notify::Kind::Info, title, detail);
    features::restart::confirm(pause_screen);
}

} // namespace

void features::best_time::load() {
    char path[MAX_PATH];
    if (!config::file_path(kFileName, path, sizeof(path))) return;
    FILE* f = fopen(path, "r");
    if (!f) return;

    std::lock_guard<std::mutex> lock(s_mutex);
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strrchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char*      end     = nullptr;
        const long time_ms = strtol(eq + 1, &end, 10);
        if (time_ms > 0 && time_ms < kMaxTimeMs)
            s_targets[line] = { static_cast<int32_t>(time_ms), strstr(end, kTypedMark) != nullptr };
    }
    fclose(f);
    logger::write("[best] loaded %d time(s)\n", static_cast<int>(s_targets.size()));
}

void features::best_time::career_starting(int32_t event_id) {
    starting("career:" + std::to_string(event_id), 0);
}

void features::best_time::daily_event_starting(const void* event_id) {
    starting(daily_event_key(event_id), game_best_ms());
}

void features::best_time::tick(uintptr_t car, int64_t delta_us) {
    if (!s_racing || delta_us <= 0) return;
    if (!s_moving) {
        const Vec3 v = game::car::velocity(car);
        s_moving = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z) >= kMovingSpeed;
        if (!s_moving) return;
    }
    s_time_us += delta_us;
    const int32_t best_ms = s_best_ms;
    const bool    too_slow = best_ms > 0 && s_time_us + kStartLagUs > int64_t{best_ms} * 1000;
    if (too_slow && !s_too_slow) {
        s_too_slow_at = GetTickCount64();
        s_next_pause  = 0;
        s_reported    = false;
        logger::write("[best] too slow at %.2f s, to beat=%d ms, %s\n",
                      static_cast<double>(s_time_us) / 1e6, best_ms,
                      may_restart() ? "restarting" : "not allowed to restart");
    }
    s_too_slow = too_slow;
}

bool features::best_time::restart_pending() {
    if (!s_too_slow || !may_restart()) return false;
    if (GetTickCount64() - s_too_slow_at < kMaxPendingMs) return true;
    if (!s_reported) {
        s_reported = true;
        logger::write("[best] no restart after %llu ms\n", kMaxPendingMs);
        farm::log_screens(offsets::PAUSE_VT_ASK_RESTART);
    }
    return false;
}

void features::best_time::race_finished(const uint8_t* stats) {
    s_racing   = false;
    s_too_slow = false;
    // A race that was not completed has no position, and its time would be too good.
    if (stats[offsets::RACE_STATS_POSITION] == 0) return;
    const uint32_t time_us = mem::read<uint32_t>(
        reinterpret_cast<uintptr_t>(stats) + offsets::RACE_STAT_OFFSETS[offsets::RACE_STAT_LAST_TIME]);
    const int32_t  time_ms = static_cast<int32_t>(time_us / 1000);
    if (time_ms <= 0 || time_ms >= kMaxTimeMs) return;

    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_event.empty()) return;
    const int32_t best_ms = s_best_ms;
    logger::write("[best] %s finished in %d ms, to beat=%d ms\n", s_event.c_str(), time_ms, best_ms);
    if ((best_ms > 0 && time_ms >= best_ms) || (s_game_ms > 0 && time_ms >= s_game_ms)) return;
    store(time_ms, false);

    char text[16];
    format(time_ms, text, sizeof(text));
    notify::push(notify::Kind::Info, "New best time", text);
}

void features::best_time::tick_screens() {
    watch_open_event();
    if (!s_too_slow || !may_restart()) return;
    void* const pause = farm::clickable_screen(offsets::PAUSE_VT_ASK_RESTART,
                                               offsets::PAUSE_ASK_RESTART_RVA, kPauseSettleMs);
    if (pause) {
        confirm_restart(pause);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (now < s_next_pause) return;
    s_next_pause = now + kPauseRetryMs;
    void* hud = farm::clickable_screen(offsets::HUD_VT_PAUSE, offsets::HUD_PAUSE_RVA, 0);
    // Does nothing while the menu is already open.
    if (hud) mem::vcall<void>(hud, offsets::HUD_VT_PAUSE);
}

features::best_time::Status features::best_time::status() {
    std::lock_guard<std::mutex> lock(s_mutex);
    const auto known = s_targets.find(s_event);
    return { !s_event.empty(), s_best_ms, known != s_targets.end() && known->second.typed, s_restarts };
}

void features::best_time::set_best(int32_t time_ms) {
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_event.empty()) return;
    store(time_ms, true);
    logger::write("[best] %s: time to beat set to %d ms by hand\n", s_event.c_str(), time_ms);
}

void features::best_time::format(int32_t time_ms, char* out, size_t size) {
    snprintf(out, size, "%d:%02d.%03d", time_ms / 60000, time_ms / 1000 % 60, time_ms % 1000);
}

bool features::best_time::parse(const char* text, int32_t& time_ms) {
    long        minutes = 0;
    const char* rest    = text;
    char*       end     = nullptr;
    if (strchr(text, ':')) {
        minutes = strtol(text, &end, 10);
        if (end == text || *end != ':' || minutes < 0 || minutes >= 60) return false;
        rest = end + 1;
    }
    const double seconds = strtod(rest, &end);
    if (end == rest || *end != '\0' || !(seconds >= 0.0) || seconds >= (rest == text ? 3600.0 : 60.0))
        return false;
    time_ms = static_cast<int32_t>(minutes * 60000 + std::lround(seconds * 1000.0));
    return time_ms > 0 && time_ms < kMaxTimeMs;
}
