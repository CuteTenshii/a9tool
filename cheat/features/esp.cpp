#include "esp.h"
#include "../offsets.h"
#include "../utils/memory.h"
#include "../utils/math.h"

#include <imgui.h>
#include <cstdio>
#include <cstring>

bool features::esp::enabled      = false;
bool features::esp::show_names   = true;
bool features::esp::show_distance = true;
bool features::esp::show_health  = false;

// Internal player snapshot (populated each frame from game memory)
struct PlayerInfo {
    Vec3  pos;
    Vec2  screen;
    float distance;
    char  name[64];
    bool  onScreen;
};

static uintptr_t get_world() {
    // TODO: update once WORLD_PTR is a real offset
    // Example: return mem::read<uintptr_t>(mem::module_base() + offsets::WORLD_PTR);
    return mem::read<uintptr_t>(mem::module_base() + offsets::WORLD_PTR);
}

void features::esp::render() {
    if (!enabled) return;

    // Bail out if offsets haven't been filled in yet
    if (offsets::WORLD_PTR == 0 || offsets::VIEW_PROJ_MTX == 0)
        return;

    uintptr_t world = get_world();
    if (!world) return;

    int playerCount = mem::read<int>(world + offsets::PLAYER_COUNT);
    if (playerCount <= 0 || playerCount > 64) return;

    uintptr_t localPlayer = mem::read<uintptr_t>(world + offsets::LOCAL_PLAYER);
    Vec3 localPos = {};
    if (localPlayer)
        localPos = mem::read<Vec3>(localPlayer + offsets::PLAYER_POS);

    // View-projection matrix (absolute address or derived from cam object)
    const float* vp = reinterpret_cast<const float*>(offsets::VIEW_PROJ_MTX);

    ImGuiIO& io  = ImGui::GetIO();
    int vw = static_cast<int>(io.DisplaySize.x);
    int vh = static_cast<int>(io.DisplaySize.y);

    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    uintptr_t playerList = mem::read<uintptr_t>(world + offsets::PLAYER_LIST);

    for (int i = 0; i < playerCount; i++) {
        uintptr_t player = mem::read<uintptr_t>(playerList + i * sizeof(uintptr_t));
        if (!player || player == localPlayer) continue;

        PlayerInfo p{};
        p.pos      = mem::read<Vec3>(player + offsets::PLAYER_POS);
        p.distance = math::distance(localPos, p.pos);
        p.onScreen = math::world_to_screen(p.pos, vp, vw, vh, p.screen);

        if (show_names) {
            const char* namePtr = reinterpret_cast<const char*>(player + offsets::PLAYER_NAME);
            strncpy(p.name, namePtr, sizeof(p.name) - 1);
            p.name[sizeof(p.name) - 1] = '\0';
        }

        if (!p.onScreen) continue;

        // Bounding box — size scales with distance; tweak the constants for your game's scale
        float boxH = 5000.f / p.distance;
        float boxW = boxH * 0.4f;
        float x0 = p.screen.x - boxW * 0.5f;
        float y0 = p.screen.y - boxH;

        dl->AddRect(
            ImVec2(x0, y0), ImVec2(x0 + boxW, y0 + boxH),
            IM_COL32(255, 50, 50, 220), 0.f, 0, 1.5f
        );

        float labelY = y0 - 14.f;

        if (show_names && p.name[0]) {
            dl->AddText(ImVec2(p.screen.x, labelY), IM_COL32(255, 255, 255, 230), p.name);
            labelY -= 14.f;
        }

        if (show_distance) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.0fm", p.distance);
            dl->AddText(ImVec2(p.screen.x, labelY), IM_COL32(180, 220, 255, 200), buf);
        }

        if (show_health) {
            float hp = mem::read<float>(player + offsets::PLAYER_HEALTH);
            char buf[32];
            snprintf(buf, sizeof(buf), "HP %.0f", hp);
            dl->AddText(ImVec2(x0 + boxW + 4.f, y0), IM_COL32(100, 255, 100, 220), buf);
        }
    }
}
