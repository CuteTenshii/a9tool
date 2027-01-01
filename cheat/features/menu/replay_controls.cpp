#include "sections.h"
#include "../fov.h"
#include "../replay.h"
#include "../replay_hud.h"
#include <imgui.h>
#include <cstdio>
#include <initializer_list>

void features::menu::replay_controls(bool& changed) {
    using namespace features::replay;
    if (!playing()) return;

    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.85f), ImGuiCond_FirstUseEver,
                            ImVec2(0.5f, 1.0f));
    ImGui::Begin("Replay", nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);

    // While dragging, the replay runs on and would pull the handle away from the mouse.
    static float s_dragged  = 0.0f;
    static bool  s_dragging = false;
    float position = s_dragging ? s_dragged : time_seconds();
    const int at    = static_cast<int>(position);
    const int total = static_cast<int>(duration_seconds());
    char label[32];
    snprintf(label, sizeof(label), "%d:%02d / %d:%02d", at / 60, at % 60, total / 60, total % 60);
    ImGui::SetNextItemWidth(display.x * 0.4f);
    ImGui::SliderFloat("##time", &position, 0.0f, duration_seconds(), label,
                       ImGuiSliderFlags_NoInput);
    // Only on release: every jump sets up all cars again.
    if (ImGui::IsItemDeactivatedAfterEdit()) seek(position);
    s_dragging = ImGui::IsItemActive();
    s_dragged  = position;

    const bool is_paused = paused();
    if (ImGui::Button(is_paused ? "Play" : "Pause", ImVec2(ImGui::GetFontSize() * 4.0f, 0.0f)))
        set_paused(!is_paused);
    for (const float choice : { 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f }) {
        ImGui::SameLine();
        snprintf(label, sizeof(label), "%gx", static_cast<double>(choice));
        if (ImGui::RadioButton(label, speed() == choice)) set_speed(choice);
    }
    ImGui::BeginDisabled(!features::fov::available());
    changed |= ImGui::Checkbox("Race HUD", &features::replay_hud::enabled);
    ImGui::SetItemTooltip("Shows the game's own race HUD: nitro bar, speed and the names above\n"
                          "cars. Needs a9tool to be injected before the race ends.");
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Rivals' nitro", &features::replay_hud::nitro_bars_enabled);
    ImGui::SetItemTooltip("Draws a small nitro bar below every other car. Orange while it fires.");
    ImGui::EndDisabled();
    ImGui::End();
}
