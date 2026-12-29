#define WIN32_LEAN_AND_MEAN
#include "esp.h"
#include "features.h"
#include "../game/hud.h"
#include "../game/race.h"
#include "../utils/log.h"
#include <windows.h>
#include <imgui.h>
#include <algorithm>

bool features::replay_hud::enabled            = false;
bool features::replay_hud::nitro_bars_enabled = false;

namespace {

constexpr float kMaxMetres = 300.0f;

constexpr ImU32 kBarBack   = IM_COL32(0, 0, 0, 170);
constexpr ImU32 kBarFill   = IM_COL32(80, 170, 255, 255);
constexpr ImU32 kBarFiring = IM_COL32(255, 150, 40, 255);

struct Bar {
    Vec2  at; // fractions of the screen
    float metres;
    float nitro;
    bool  firing;
};

struct Frame {
    Bar bars[game::MAX_RACERS];
    int count = 0;
};

// Written by the game's thread, drawn by the render thread.
SRWLOCK s_lock = SRWLOCK_INIT;
Frame   s_frame;

void update_race_hud() {
    static bool s_shown = false;
    if (!features::replay::playing()) {
        s_shown = false; // from here on the game shows and hides it by itself again
        return;
    }
    const bool show = features::replay_hud::enabled;
    if (!show && !s_shown) return;
    if (!game::hud::set_visible(show)) return;
    if (show != s_shown) logger::write("[replay hud] race HUD %s\n", show ? "shown" : "hidden");
    s_shown = show;
}

void update_bars(const game::CameraPose& pose) {
    if (!features::replay_hud::nitro_bars_enabled || !features::replay::playing()) return;

    Frame frame;
    for (const game::RacerSnapshot& racer : game::g_racers) {
        if (!racer.valid || racer.isLocal) continue;
        const float metres = math::distance(racer.pos, pose.position);
        Vec2        at{};
        if (metres > kMaxMetres || !game::project(pose, racer.pos, at)) continue;
        frame.bars[frame.count++] = {at, metres, racer.nitroNorm, racer.nitroActive};
    }
    // The closest car is drawn last, on top of the others.
    std::sort(frame.bars, frame.bars + frame.count,
              [](const Bar& a, const Bar& b) { return a.metres > b.metres; });

    AcquireSRWLockExclusive(&s_lock);
    s_frame = frame;
    ReleaseSRWLockExclusive(&s_lock);
}

} // namespace

void features::replay_hud::update(const game::CameraPose& pose) {
    update_race_hud();
    update_bars(pose);
    esp::update_replay(pose);
}

void features::replay_hud::render() {
    if (!nitro_bars_enabled || !replay::playing()) return;

    AcquireSRWLockShared(&s_lock);
    const Frame frame = s_frame;
    ReleaseSRWLockShared(&s_lock);

    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const ImVec2 size(screen.y * 0.06f, screen.y * 0.005f);
    ImDrawList*  list = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < frame.count; ++i) {
        const Bar& bar = frame.bars[i];
        // Below the car: the game's own name tag is above it.
        const ImVec2 at(bar.at.x * screen.x - size.x * 0.5f, bar.at.y * screen.y + size.y);
        const float  filled = size.x * std::clamp(bar.nitro, 0.0f, 1.0f);
        list->AddRectFilled(ImVec2(at.x - 1, at.y - 1),
                            ImVec2(at.x + size.x + 1, at.y + size.y + 1), kBarBack);
        list->AddRectFilled(at, ImVec2(at.x + filled, at.y + size.y),
                            bar.firing ? kBarFiring : kBarFill);
    }
}
