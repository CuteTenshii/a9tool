#include "esp.h"
#include "../game/race.h"
#include <imgui.h>
#include <cstdio>
#include <cmath>

bool features::esp::enabled = false;

void features::esp::render() {
    if (!enabled) return;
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
    float minZ = game::g_racers[first].pos.z, maxZ = minZ;
    for (int i = first + 1; i < count; i++) {
        if (!game::g_racers[i].valid) continue;
        float wx = game::g_racers[i].pos.x;
        float wz = game::g_racers[i].pos.z;
        if (wx < minX) minX = wx;
        if (wx > maxX) maxX = wx;
        if (wz < minZ) minZ = wz;
        if (wz > maxZ) maxZ = wz;
    }

    float rangeX = maxX - minX + 1.f;
    float rangeZ = maxZ - minZ + 1.f;
    float range  = rangeX > rangeZ ? rangeX : rangeZ;
    float scale  = (PANEL_SIZE - 10.f) / range;

    float centerX = (minX + maxX) * 0.5f;
    float centerZ = (minZ + maxZ) * 0.5f;

    for (int i = 0; i < count; i++) {
        if (!game::g_racers[i].valid) continue;

        float sx = px + PANEL_SIZE * 0.5f + (game::g_racers[i].pos.x - centerX) * scale;
        float sy = py + PANEL_SIZE * 0.5f + (game::g_racers[i].pos.z - centerZ) * scale;

        ImU32 col = (i == 0) ? IM_COL32(0, 255, 0, 255) : IM_COL32(255, 60, 60, 255);
        float r   = (i == 0) ? 5.f : 3.5f;
        dl->AddCircleFilled(ImVec2(sx, sy), r, col);
    }

    // Speed and nitro readout for local player (racer 0)
    if (game::g_racers[0].valid) {
        Vec3 v = game::g_racers[0].velocity;
        float spd   = sqrtf(v.x*v.x + v.y*v.y + v.z*v.z);
        float nitro = game::g_racers[0].nitroNorm * 100.f;
        char buf[80];
        snprintf(buf, sizeof(buf), "Spd: %.1f  Nitro: %.0f%%", spd, nitro);
        dl->AddText(ImVec2(px, py + PANEL_SIZE + 3.f), IM_COL32(200, 220, 255, 220), buf);
    }
}
