#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>
#include <atomic>

namespace {

constexpr int64_t kNoSeek = -1;

// Reaching the end makes the game start the replay over, so a jump stops short of it.
constexpr int64_t kEndMarginUs = 100'000;

// Without a tick for this long the replay is over. An unfocused game runs at 1 frame a second.
constexpr uint64_t kStaleMs = 2500;

// Enough race steps for the cars to settle at their new place when seeking while paused.
constexpr int kStepsAfterSeek = 3;

using Update_t = void*(*)(void* clock, const int64_t* delta_us);

Update_t o_update = nullptr;

// Game thread only.
int s_steps_after_seek = 0;

// Written by the game thread, read by the overlay.
std::atomic<int64_t>  s_time{0};
std::atomic<int64_t>  s_duration{0};
std::atomic<uint64_t> s_last_tick{0};

// Written by the overlay, read by the game thread.
std::atomic<int64_t> s_seek{kNoSeek};
std::atomic<float>   s_speed{1.0f};
std::atomic<bool>    s_paused{false};

int64_t duration_of(void* recording) {
    int64_t duration = 0;
    mem::vcall<int64_t*>(recording, offsets::RECORDING_VT_DURATION, &duration);
    return duration;
}

void forget_controls() {
    s_seek   = kNoSeek;
    s_speed  = 1.0f;
    s_paused = false;
    s_steps_after_seek = 0;
}

// The cars read the clock only when a replay starts, so a jump restarts it at the new time,
// the way the game does when a replay loops.
void restart_at(void* clock, int64_t time) {
    uint8_t* const controls = static_cast<uint8_t*>(clock) + offsets::REPLAY_CLOCK_CONTROLS;
    mem::vcall<void>(controls, offsets::REPLAY_VT_STOP);
    mem::vcall<void>(controls, offsets::REPLAY_VT_SET_TIME, &time);
    mem::vcall<void>(controls, offsets::REPLAY_VT_START);
}

void* hk_update(void* clock, const int64_t* delta_us) {
    hookguard::Scope guard;
    const uintptr_t address   = reinterpret_cast<uintptr_t>(clock);
    void* const     recording = mem::read<void*>(address + offsets::REPLAY_CLOCK_RECORDING);
    if (!recording || !mem::read<uint8_t>(address + offsets::REPLAY_CLOCK_PLAYING))
        return o_update(clock, delta_us);

    const int64_t  duration = duration_of(recording);
    const uint64_t now      = GetTickCount64();

    static void* s_recording = nullptr;
    if (recording != s_recording || now - s_last_tick > kStaleMs) {
        s_recording = recording;
        forget_controls();
        logger::write("[replay] playing, clock %p, recording %p, %.2f of %.2f s\n", clock, recording,
                      mem::read<int64_t>(address + offsets::REPLAY_CLOCK_TIME) / 1e6, duration / 1e6);
    }

    const int64_t target = s_seek.exchange(kNoSeek);
    if (target != kNoSeek) {
        const int64_t last = std::max<int64_t>(duration - kEndMarginUs, 0);
        restart_at(clock, std::clamp<int64_t>(target, 0, last));
    }

    void* const result = o_update(clock, delta_us);

    s_time      = mem::read<int64_t>(address + offsets::REPLAY_CLOCK_TIME);
    s_duration  = duration;
    s_last_tick = now;
    return result;
}

} // namespace

void features::replay::install_hook(uintptr_t base) {
    hook::create("replay_clock", base, offsets::REPLAY_CLOCK_UPDATE_RVA, hk_update, &o_update);
}

bool features::replay::playing() {
    const uint64_t last = s_last_tick;
    return last && GetTickCount64() - last <= kStaleMs;
}

float features::replay::next_step_speed() {
    if (!s_paused) return s_speed;
    if (s_seek != kNoSeek) s_steps_after_seek = kStepsAfterSeek;
    if (s_steps_after_seek > 0) {
        --s_steps_after_seek;
        return 1.0f;
    }
    // The clock stands still with the race, so nothing else keeps a paused replay alive.
    s_last_tick = GetTickCount64();
    return 0.0f;
}

float features::replay::time_seconds()     { return static_cast<float>(s_time / 1e6); }
float features::replay::duration_seconds() { return static_cast<float>(s_duration / 1e6); }

void features::replay::seek(float seconds) {
    s_seek = std::max<int64_t>(static_cast<int64_t>(seconds * 1e6), 0);
    logger::write("[replay] seek from %.2f to %.2f s\n", s_time / 1e6, static_cast<double>(seconds));
}

float features::replay::speed()              { return s_speed; }
void  features::replay::set_speed(float speed) {
    s_speed = speed;
    logger::write("[replay] speed %.2fx\n", static_cast<double>(speed));
}

bool features::replay::paused()                { return s_paused; }
void features::replay::set_paused(bool paused) {
    s_paused = paused;
    logger::write("[replay] %s at %.2f s\n", paused ? "paused" : "resumed", s_time / 1e6);
}
