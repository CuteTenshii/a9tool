#include "menu.h"
#include "esp.h"
#include "speedhack.h"

#include <imgui.h>
#include <windows.h>

bool features::menu::visible = true;

void features::menu::render() {
    // Toggle menu with INSERT
    if (GetAsyncKeyState(VK_INSERT) & 1)
        visible = !visible;

    // ESP is always rendered when enabled, regardless of menu visibility
    esp::render();

    // Speedhack is applied every frame when enabled
    speedhack::apply();

    if (!visible) return;

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(380, 260), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(
        ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
        ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f)
    );

    ImGui::Begin("a9tool", &visible, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize);

    if (ImGui::BeginTabBar("tabs")) {

        if (ImGui::BeginTabItem("ESP")) {
            ImGui::Checkbox("Enable ESP",      &esp::enabled);
            if (esp::enabled) {
                ImGui::Indent();
                ImGui::Checkbox("Names",    &esp::show_names);
                ImGui::Checkbox("Distance", &esp::show_distance);
                ImGui::Checkbox("Health",   &esp::show_health);
                ImGui::Unindent();
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Speed")) {
            ImGui::Checkbox("Speed hack", &speedhack::enabled);
            if (speedhack::enabled) {
                ImGui::Indent();
                ImGui::SliderFloat("Multiplier", &speedhack::multiplier, 1.0f, 10.0f, "%.1fx");
                ImGui::Unindent();
            }
            ImGui::Separator();
            ImGui::TextDisabled("Note: if the server validates speed server-side,");
            ImGui::TextDisabled("writing the client value will be rubber-banded.");
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Debug")) {
            ImGui::TextDisabled("INSERT  — toggle menu");
            ImGui::TextDisabled("END     — unload cheat");
            ImGui::Separator();
            ImGui::Text("Display: %.0f x %.0f", io.DisplaySize.x, io.DisplaySize.y);
            ImGui::Text("FPS:     %.1f", io.Framerate);
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
}
