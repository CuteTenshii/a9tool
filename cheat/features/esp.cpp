#include "esp.h"
#include "camera.h"
#include "../game/race.h"
#include "../utils/math.h"
#include <imgui.h>
#include <cstdio>
#include <cmath>

bool features::esp::enabled       = false;
bool features::esp::world_enabled = false;
bool features::esp::show_distance = true;

static void render_world();
static void render_minimap();

void features::esp::render() {
    if (!game::race_running()) return;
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

// Boxes drawn over the cars themselves, using the matrix features::camera found.
// This is what math::world_to_screen was written for; until the matrix search
// existed there was no VP matrix to feed it.
static void render_world() {
    if (!features::esp::world_enabled) return;
    if (game::g_racer_count <= 0) return;

    float vp[16];
    if (!features::camera::get(vp)) return;

    ImGuiIO& io = ImGui::GetIO();
    int vw = static_cast<int>(io.DisplaySize.x);
    int vh = static_cast<int>(io.DisplaySize.y);
    if (vw <= 0 || vh <= 0) return;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    const int count = game::g_racer_count < game::MAX_RACERS
                        ? game::g_racer_count : game::MAX_RACERS;

    for (int i = 0; i < count; i++) {
        const game::RacerSnapshot& r = game::g_racers[i];
        if (!r.valid) continue;
        if (r.isLocal) continue;   // no point boxing the car you are driving

        Vec2  base, top;
        float depth = 0.f;
        // Project the ground point and a point one car-height above it; the gap
        // between them is the on-screen size, so the box shrinks with distance
        // without needing the camera position.
        Vec3 above{ r.pos.x, r.pos.y, r.pos.z + 1.8f };
        if (!math::world_to_screen(r.pos, vp, vw, vh, base, &depth)) continue;
        if (!math::world_to_screen(above, vp, vw, vh, top)) continue;

        float h = base.y - top.y;
        if (h < 4.0f)   h = 4.0f;
        if (h > 400.0f) continue;      // implausibly close: skip rather than fill the screen
        float w = h * 0.9f;

        ImVec2 tl(base.x - w * 0.5f, base.y - h);
        ImVec2 br(base.x + w * 0.5f, base.y);

        dl->AddRect(tl, br, IM_COL32(0, 0, 0, 180), 0.f, 0, 3.0f);
        dl->AddRect(tl, br, IM_COL32(255, 80, 80, 255), 0.f, 0, 1.5f);

        if (features::esp::show_distance) {
            char label[32];
            snprintf(label, sizeof(label), "%.0fm", depth);
            ImVec2 sz = ImGui::CalcTextSize(label);
            ImVec2 at(base.x - sz.x * 0.5f, br.y + 2.f);
            dl->AddText(ImVec2(at.x + 1, at.y + 1), IM_COL32(0, 0, 0, 200), label);
            dl->AddText(at, IM_COL32(220, 230, 255, 230), label);
        }
    }
}
