#include "menu.h"
#include "esp.h"
#include "features.h"
#include "../game/race.h"
#include "../offsets.h"
#include "../utils/memory.h"

#include <imgui.h>
#include <windows.h>
#include <cstdio>

bool features::menu::visible  = true;
bool features::menu::show_fps = false;

void features::menu::render() {
    if (GetAsyncKeyState(VK_INSERT) & 1)
        visible = !visible;

    features::esp::render();

    if (features::menu::show_fps) {
        ImGuiIO& fps_io = ImGui::GetIO();
        ImGui::SetNextWindowSize(ImVec2(120, 36), ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("##fps", nullptr,
            ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoInputs     |
            ImGuiWindowFlags_NoNav        |
            ImGuiWindowFlags_NoMove       |
            ImGuiWindowFlags_NoSavedSettings);
        ImGui::Text("FPS  %.1f", fps_io.Framerate);
        ImGui::End();
    }

    if (!visible) return;

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(380, 280), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(
        ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
        ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f)
    );

    ImGui::Begin("a9tool", &visible, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize);

    if (ImGui::BeginTabBar("tabs")) {

        if (ImGui::BeginTabItem("ESP")) {
            ImGui::Checkbox("Minimap ESP", &features::esp::enabled);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Race")) {
            ImGui::Checkbox("Speed hack", &features::speedhack::enabled);
            ImGui::SetItemTooltip("Scales the delta time Race::Update runs on, so the\n"
                                  "whole race simulation advances faster.");
            if (features::speedhack::enabled) {
                ImGui::Indent();
                ImGui::SliderFloat("Multiplier", &features::speedhack::multiplier,
                                   features::speedhack::MIN_MULTIPLIER,
                                   features::speedhack::MAX_MULTIPLIER, "%.1fx");
                ImGui::Unindent();
            }
            ImGui::Separator();
            ImGui::Checkbox("Infinite nitro",  &features::nitro::enabled);
            ImGui::Checkbox("Invulnerability", &features::invuln::enabled);
            ImGui::SetItemTooltip("Rewrites the local player isInvulnerable flag every frame.");
            ImGui::Separator();
            ImGui::Checkbox("Unlimited tokens", &features::tokens::enabled);
            if (features::tokens::enabled) {
                ImGui::Indent();
                ImGui::InputInt("Amount", &features::tokens::fixed_value);
                if (features::tokens::fixed_value < 0) features::tokens::fixed_value = 0;
                ImGui::Unindent();
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Debug")) {
            ImGui::TextDisabled("INSERT  — toggle menu");
            ImGui::TextDisabled("END     — unload cheat");
            ImGui::Separator();
            ImGui::Checkbox("FPS overlay", &features::menu::show_fps);
            ImGui::Separator();
            ImGui::Text("Display: %.0f x %.0f", io.DisplaySize.x, io.DisplaySize.y);
            ImGui::Text("FPS:     %.1f", io.Framerate);
            ImGui::Separator();
            ImGui::Text("race ptr:    %p", game::g_race);
            ImGui::Text("racer count: %d", game::g_racer_count);
            if (game::g_racer_count > 0 && game::g_racers[0].valid) {
                char buf[80];
                snprintf(buf, sizeof(buf), "pos0: %.1f  %.1f  %.1f",
                    game::g_racers[0].pos.x,
                    game::g_racers[0].pos.y,
                    game::g_racers[0].pos.z);
                ImGui::TextUnformatted(buf);
            }
            ImGui::Separator();
            {
                features::tokens::Chain c;
                bool live = features::tokens::resolve(mem::module_base(), c);
                ImGui::Text("app_mgr:  %p", (void*)c.app_mgr);
                ImGui::Text("prof_mgr: %p", (void*)c.profile_mgr);
                ImGui::Text("prof_obj: %p", (void*)c.profile_obj);
                if (live) ImGui::Text("tokens:   %d",
                    mem::read<int32_t>(c.profile_obj + offsets::TOKENS_FIELD_OFF));
                else      ImGui::TextDisabled("tokens:   chain not resolved");
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
}
