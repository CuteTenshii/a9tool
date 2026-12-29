#define WIN32_LEAN_AND_MEAN
#include "esp.h"
#include "features.h"
#include "../game/hud.h"
#include "../game/race.h"
#include "../utils/log.h"
#include "../utils/math.h"
#include <windows.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

bool features::esp::enabled       = false;
bool features::esp::world_enabled = false;
bool features::esp::show_distance = true;

static void render_world();
static void render_minimap();

void features::esp::render() {
    if (!game::race_running() && !features::replay::playing()) return;
    render_world();
    render_minimap();
}

static void render_minimap() {
    if (!features::esp::enabled) return;
    if (game::g_racer_count <= 0) return;

    ImGuiIO& io = ImGui::GetIO();

    constexpr float PANEL_SIZE = 200.f;
    constexpr float MARGIN     = 10.f;

    float px = io.DisplaySize.x - PANEL_SIZE - MARGIN;
    float py = MARGIN;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    dl->AddRectFilled(ImVec2(px, py), ImVec2(px + PANEL_SIZE, py + PANEL_SIZE),
                      IM_COL32(0, 0, 0, 160));
    dl->AddRect(ImVec2(px, py), ImVec2(px + PANEL_SIZE, py + PANEL_SIZE),
                IM_COL32(100, 100, 100, 200));

    // Compute world bounding box for dynamic minimap scale.
    // Seeded from the first *valid* racer — racer 0 can be stale between races,
    // and using its position then squashes every marker into one corner.
    const int count = game::g_racer_count < game::MAX_RACERS
                        ? game::g_racer_count : game::MAX_RACERS;
    int first = -1;
    for (int i = 0; i < count; i++)
        if (game::g_racers[i].valid) { first = i; break; }
    if (first < 0) return;

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[esp] minimap drawn at %.0f, %.0f on a %.0fx%.0f screen\n", px, py,
                      io.DisplaySize.x, io.DisplaySize.y);
    }

    float minX = game::g_racers[first].pos.x, maxX = minX;
    float minY = game::g_racers[first].pos.y, maxY = minY;
    for (int i = first + 1; i < count; i++) {
        if (!game::g_racers[i].valid) continue;
        float wx = game::g_racers[i].pos.x;
        float wy = game::g_racers[i].pos.y;
        if (wx < minX) minX = wx;
        if (wx > maxX) maxX = wx;
        if (wy < minY) minY = wy;
        if (wy > maxY) maxY = wy;
    }

    float rangeX = maxX - minX + 1.f;
    float rangeY = maxY - minY + 1.f;
    float range  = rangeX > rangeY ? rangeX : rangeY;
    float scale  = (PANEL_SIZE - 10.f) / range;

    float centerX = (minX + maxX) * 0.5f;
    float centerY = (minY + maxY) * 0.5f;

    for (int i = 0; i < count; i++) {
        if (!game::g_racers[i].valid) continue;

        float sx = px + PANEL_SIZE * 0.5f + (game::g_racers[i].pos.x - centerX) * scale;
        float sy = py + PANEL_SIZE * 0.5f + (game::g_racers[i].pos.y - centerY) * scale;

        const bool local = game::g_racers[i].isLocal;
        ImU32 col = local ? IM_COL32(0, 255, 0, 255) : IM_COL32(255, 60, 60, 255);
        float r   = local ? 5.f : 3.5f;
        dl->AddCircleFilled(ImVec2(sx, sy), r, col);
    }

    for (int i = 0; i < count; i++) {
        const game::RacerSnapshot& me = game::g_racers[i];
        if (!me.valid || !me.isLocal) continue;
        Vec3 v = me.velocity;
        float spd   = sqrtf(v.x*v.x + v.y*v.y + v.z*v.z);
        float nitro = me.nitroNorm * 100.f;
        char buf[80];
        snprintf(buf, sizeof(buf), "Spd: %.1f  Nitro: %.0f%%", spd, nitro);
        dl->AddText(ImVec2(px, py + PANEL_SIZE + 3.f), IM_COL32(200, 220, 255, 220), buf);
        break;
    }
}

namespace {

constexpr float kCarHeight = 1.8f;

// Positions and heights are fractions of the screen.
struct Box {
    Vec2  base;
    float height;
    float metres;
};

// Written by the game's thread, drawn by the render thread.
SRWLOCK   s_lock       = SRWLOCK_INIT;
Box       s_boxes[game::MAX_RACERS];
int       s_box_count  = 0;
ULONGLONG s_boxes_time = 0;

const game::RacerSnapshot* local_racer() {
    for (const game::RacerSnapshot& racer : game::g_racers)
        if (racer.valid && racer.isLocal) return &racer;
    return nullptr;
}

template<typename Project>
void place_boxes(Project project) {
    Box         boxes[game::MAX_RACERS];
    int         count = 0;
    const auto* local = local_racer();
    for (const game::RacerSnapshot& racer : game::g_racers) {
        if (!racer.valid || racer.isLocal || !local) continue;
        Vec2       base{}, top{};
        const Vec3 roof{racer.pos.x, racer.pos.y, racer.pos.z + kCarHeight};
        if (!project(racer.pos, base) || !project(roof, top)) continue;
        boxes[count++] = {base, base.y - top.y, math::distance(racer.pos, local->pos)};
    }

    static bool s_logged = false;
    if (count && !s_logged) {
        s_logged = true;
        logger::write("[esp] first box at %.2f, %.2f, height %.3f, %.0f m away\n", boxes[0].base.x,
                      boxes[0].base.y, boxes[0].height, boxes[0].metres);
    }

    AcquireSRWLockExclusive(&s_lock);
    std::copy(boxes, boxes + count, s_boxes);
    s_box_count  = count;
    s_boxes_time = GetTickCount64();
    ReleaseSRWLockExclusive(&s_lock);
}

} // namespace

void features::esp::update(void* camera) {
    if (!world_enabled || !camera || replay::playing()) return;
    place_boxes([camera](const Vec3& world, Vec2& out) {
        return game::hud::project(camera, world, out);
    });
}

void features::esp::update_replay(const game::CameraPose& pose) {
    if (!world_enabled || !replay::playing()) return;
    place_boxes([&pose](const Vec3& world, Vec2& out) { return game::project(pose, world, out); });
}

static void render_world() {
    if (!features::esp::world_enabled) return;

    // The HUD stops updating in the pause menu and in cutscenes.
    constexpr ULONGLONG kStaleMs = 200;
    Box boxes[game::MAX_RACERS];
    AcquireSRWLockShared(&s_lock);
    const int  count = s_box_count;
    const bool stale = GetTickCount64() - s_boxes_time > kStaleMs;
    std::copy(s_boxes, s_boxes + count, boxes);
    ReleaseSRWLockShared(&s_lock);
    if (stale) return;

    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImDrawList*  dl     = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < count; i++) {
        const Box&  box = boxes[i];
        const float x   = box.base.x * screen.x;
        const float y   = box.base.y * screen.y;
        const float h   = std::max(box.height * screen.y, 4.0f);
        if (h > screen.y * 0.5f) continue; // so close that the box would cover the screen
        const float w = h * 0.9f;

        const ImVec2 tl(x - w * 0.5f, y - h);
        const ImVec2 br(x + w * 0.5f, y);
        dl->AddRect(tl, br, IM_COL32(0, 0, 0, 180), 0.f, 0, 3.0f);
        dl->AddRect(tl, br, IM_COL32(255, 80, 80, 255), 0.f, 0, 1.5f);

        if (features::esp::show_distance) {
            char label[32];
            snprintf(label, sizeof(label), "%.0f m", box.metres);
            const ImVec2 size = ImGui::CalcTextSize(label);
            const ImVec2 at(x - size.x * 0.5f, br.y + 2.f);
            dl->AddText(ImVec2(at.x + 1, at.y + 1), IM_COL32(0, 0, 0, 200), label);
            dl->AddText(at, IM_COL32(220, 230, 255, 230), label);
        }
    }
}
