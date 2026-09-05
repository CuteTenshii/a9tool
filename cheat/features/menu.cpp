#include "menu.h"
#include "camera.h"
#include "config.h"
#include "esp.h"
#include "features.h"
#include "../game/race.h"
#include "../game/racer_state.h"
#include "../game/connection.h"
#include "../game/build_guard.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"

#include <imgui.h>
#include <windows.h>
#include <cmath>
#include <cstdio>

bool features::menu::visible  = true;
bool features::menu::show_fps = false;

static const game::RacerSnapshot* local_racer() {
    const int count = game::g_racer_count < game::MAX_RACERS
                        ? game::g_racer_count : game::MAX_RACERS;
    for (int i = 0; i < count; i++)
        if (game::g_racers[i].valid && game::g_racers[i].isLocal)
            return &game::g_racers[i];
    return nullptr;
}

static const char* camera_state_name() {
    using S = features::camera::State;
    switch (features::camera::state) {
    case S::Idle:      return "idle";
    case S::Scanning:  return "scanning";
    case S::Verifying: return "verifying";
    case S::Found:     return "found";
    case S::NotFound:  return "not found";
    }
    return "?";
}

void features::menu::render() {
    if (GetAsyncKeyState(VK_INSERT) & 1) {
        visible = !visible;
        logger::write("[menu] INSERT: visible=%d\n", (int)visible);
    }

    ImGuiIO& io = ImGui::GetIO();

    features::camera::tick(static_cast<int>(io.DisplaySize.x),
                           static_cast<int>(io.DisplaySize.y));
    features::config::flush_if_dirty();
    features::esp::render();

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

    ImGui::SetNextWindowSize(ImVec2(400, 330), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(
        ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
        ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f)
    );

    ImGui::Begin("a9tool", &visible, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize);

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

        if (ImGui::BeginTabItem("ESP")) {
            changed |= ImGui::Checkbox("Minimap ESP", &features::esp::enabled);

            ImGui::Separator();
            changed |= ImGui::Checkbox("World ESP (boxes)", &features::esp::world_enabled);
            ImGui::SetItemTooltip("Draws boxes over the other cars. Needs the camera\n"
                                  "matrix, which is searched for at runtime.");
            if (features::esp::world_enabled) {
                ImGui::Indent();
                changed |= ImGui::Checkbox("Show distance", &features::esp::show_distance);
                ImGui::Unindent();
            }

            ImGui::Separator();
            ImGui::TextDisabled("Camera matrix");
            ImGui::Text("State:  %s", camera_state_name());
            ImGui::TextWrapped("%s", features::camera::status_text());
            if (features::camera::state == features::camera::State::Scanning ||
                features::camera::state == features::camera::State::Verifying) {
                ImGui::Text("Scanned: %llu MB   candidates: %u",
                            (unsigned long long)features::camera::scanned_mb,
                            features::camera::candidates_found);
                if (ImGui::Button("Stop scan")) features::camera::stop_scan();
            } else {
                if (ImGui::Button("Find camera matrix")) features::camera::start_scan();
                ImGui::SetItemTooltip("Searches memory for a matrix that projects the known\n"
                                      "racer positions onto the screen. Drive on track while\n"
                                      "it runs - it verifies candidates against moving cars.");
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Race")) {
            changed |= ImGui::Checkbox("Speed hack", &features::speedhack::enabled);
            ImGui::SetItemTooltip("Scales the delta time Race::Update runs on, so the\n"
                                  "whole race simulation advances faster.");
            if (features::speedhack::enabled) {
                ImGui::Indent();
                ImGui::SliderFloat("Multiplier", &features::speedhack::multiplier,
                                   features::speedhack::MIN_MULTIPLIER,
                                   features::speedhack::MAX_MULTIPLIER, "%.1fx");
                if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
                ImGui::Unindent();
            }
            ImGui::Separator();
            changed |= ImGui::Checkbox("Infinite nitro",  &features::nitro::enabled);
            changed |= ImGui::Checkbox("Invulnerability", &features::invuln::enabled);
            ImGui::SetItemTooltip("Rewrites the local player isInvulnerable flag every frame.");
            ImGui::Separator();
            changed |= ImGui::Checkbox("Unlimited tokens", &features::tokens::enabled);
            if (features::tokens::enabled) {
                ImGui::Indent();
                ImGui::InputInt("Amount", &features::tokens::fixed_value);
                if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
                if (features::tokens::fixed_value < 0) features::tokens::fixed_value = 0;
                ImGui::Unindent();
            }
            ImGui::Separator();
            ImGui::TextDisabled("Network");
            changed |= ImGui::Checkbox("Never go offline", &features::online::enabled);
            ImGui::SetItemTooltip("Rewrites every Offline / OfflineMode transition to Online,\n"
                                  "so the offline UI and offline quick race never engage.\n"
                                  "If the connection really is down, flows that wait on the\n"
                                  "server will hang instead of failing over.");
            if (!game::connection::hook_live) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1.f, 0.5f, 0.4f, 1.f), "(hook not installed)");
            }
            if (game::connection::last_requested >= 0) {
                ImGui::Indent();
                ImGui::TextDisabled("last state requested: %s",
                    game::connection::state_name(game::connection::last_requested));
                ImGui::Unindent();
            }

            if (!game::g_hooks_live) {
                ImGui::Separator();
                ImGui::TextColored(ImVec4(1.f, 0.5f, 0.4f, 1.f),
                                   "Race hooks inactive: %s", game::g_hook_status);
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Debug")) {
            ImGui::TextDisabled("INSERT  — toggle menu");
            ImGui::TextDisabled("END     — unload cheat");
            ImGui::Separator();
            changed |= ImGui::Checkbox("FPS overlay", &features::menu::show_fps);
            ImGui::Separator();
            ImGui::Text("Display: %.0f x %.0f", io.DisplaySize.x, io.DisplaySize.y);
            ImGui::Text("FPS:     %.1f", io.Framerate);
            ImGui::Separator();
            ImGui::Text("hooks:       %s", game::g_hook_status);
            ImGui::Text("race ptr:    %p", game::g_race);
            ImGui::Text("racer count: %d", game::g_racer_count);
            ImGui::Text("RacerState:  %s", game::racer_state::status_text());

            if (const game::RacerSnapshot* me = local_racer()) {
                float spd = sqrtf(me->velocity.x * me->velocity.x +
                                  me->velocity.y * me->velocity.y +
                                  me->velocity.z * me->velocity.z);
                ImGui::Separator();
                ImGui::TextDisabled("Local player");
                ImGui::Text("pos:      %.1f  %.1f  %.1f", me->pos.x, me->pos.y, me->pos.z);
                ImGui::Text("speed:    %.1f", spd);
                ImGui::Text("ang vel:  %.2f  %.2f  %.2f",
                            me->angVelocity.x, me->angVelocity.y, me->angVelocity.z);
                ImGui::Text("throttle: %.2f   steering: %+.2f", me->throttle, me->steering);
                ImGui::Text("nitro:    %.0f%%  %s", me->nitroNorm * 100.f,
                            me->nitroActive ? "(firing)" : "");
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

    if (changed) features::config::mark_dirty();
}
