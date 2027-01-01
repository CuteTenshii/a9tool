#include "menu.h"
#include "menu/sections.h"
#include "config.h"
#include "esp.h"
#include "farm_hud.h"
#include "notify.h"
#include "replay_hud.h"
#include "scanner.h"
#include "../game/build_guard.h"
#include "../game/camera_pose.h"
#include "../utils/hotkeys.h"
#include "../utils/log.h"
#include <imgui.h>
#include <cfloat>

bool features::menu::visible  = true;
bool features::menu::show_fps = false;

void features::menu::render() {
    if (hotkeys::consume(hotkeys::toggle_menu)) {
        visible = !visible;
        logger::write("[menu] INSERT: visible=%d\n", (int)visible);
    }

    ImGuiIO& io = ImGui::GetIO();

    if (io.WantSaveIniSettings) {
        features::config::window_layout = ImGui::SaveIniSettingsToMemory();
        io.WantSaveIniSettings = false;
        features::config::mark_dirty();
    }
    features::config::flush_if_dirty();
    features::scanner::tick();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (screen.y > 0.0f) game::set_screen_aspect(screen.x / screen.y);
    features::esp::render();
    features::replay_hud::render();
    features::notify::render();
    features::farm_hud::render();

    if (features::menu::show_fps) {
        ImGui::SetNextWindowSize(ImVec2(120, 36), ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("##fps", nullptr,
            ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoInputs     |
            ImGuiWindowFlags_NoNav        |
            ImGuiWindowFlags_NoMove       |
            ImGuiWindowFlags_NoSavedSettings);
        ImGui::Text("FPS  %.1f", io.Framerate);
        ImGui::End();
    }

    if (!visible) return;

    bool changed = false;

    replay_controls(changed);

    ImGui::SetNextWindowSize(ImVec2(400, 330), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(300, 200), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::SetNextWindowPos(
        ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
        ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f)
    );

    ImGui::Begin("a9tool", &visible, ImGuiWindowFlags_NoCollapse);
    ImGui::PushTextWrapPos(0.0f);

    // A stale build is the single most likely reason for "nothing works", so say
    // it once at the top rather than leaving it to be found in the log.
    if (!game::g_build_ok) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.45f, 0.35f, 1.f));
        ImGui::TextWrapped("%s", game::g_build_status);
        ImGui::TextWrapped("Offset-dependent features are disabled. Re-derive offsets.h "
                           "against this build; the [build] line in the log has the numbers.");
        ImGui::PopStyleColor();
        ImGui::Separator();
    }

    if (ImGui::BeginTabBar("tabs")) {

        if (ImGui::BeginTabItem("General")) {
            general_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Visuals")) {
            visuals_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Race")) {
            race_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Players")) {
            players_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Rewards")) {
            rewards_tab(changed);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Scan")) {
            scan_tab();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Debug")) {
            debug_tab(changed);
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::PopTextWrapPos();
    ImGui::End();

    if (changed) features::config::mark_dirty();
}
