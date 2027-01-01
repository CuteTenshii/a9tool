#include "sections.h"
#include "../drive_log.h"
#include "../../game/race.h"
#include "../../game/racer_state.h"
#include "../../utils/math.h"
#include <imgui.h>

static const game::RacerSnapshot* local_racer() {
    const int count = game::g_racer_count < game::MAX_RACERS
                        ? game::g_racer_count : game::MAX_RACERS;
    for (int i = 0; i < count; i++)
        if (game::g_racers[i].valid && game::g_racers[i].isLocal)
            return &game::g_racers[i];
    return nullptr;
}

void features::menu::debug_tab(bool& changed) {
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::TextDisabled("INSERT  — toggle menu");
    ImGui::TextDisabled("END     — unload cheat");
    ImGui::Separator();
    ImGui::Text("Display: %.0f x %.0f", io.DisplaySize.x, io.DisplaySize.y);
    ImGui::Text("FPS:     %.1f", io.Framerate);
    ImGui::Separator();
    changed |= ImGui::Checkbox("Log driving data", &features::drive_log::enabled);
    ImGui::SetItemTooltip("Writes your car's speed, nitro use, wall hits and race time to\n"
                          "the log.");
    ImGui::Separator();
    ImGui::Text("hooks:       %s", game::g_hook_status);
    ImGui::Text("race ptr:    %p", game::g_race);
    ImGui::Text("racer count: %d", game::g_racer_count);
    ImGui::Text("RacerState:  %s", game::racer_state::status_text());
    ImGui::Text("serialiser:  %s, %ld calls%s",
                game::racer_state::serialiser_hooked ? "hooked" : "NOT hooked",
                game::racer_state::serialiser_calls,
                game::racer_state::serialiser_last_state
                    ? (game::racer_state::serialiser_on_stack ? "  (stack buffer)"
                                                              : "  (real object)")
                    : "");
    if (game::racer_state::mode == game::racer_state::Mode::NotFound &&
        !game::racer_state::deep_running && game::g_racer_count > 0) {
        if (ImGui::SmallButton("Deep search (in a race)")) {
            // Needs live racer pointers, so it is driven from here rather
            // than started automatically.
            game::racer_state::deep_search(0, 0);
        }
        ImGui::SetItemTooltip("Sweeps every writable page for the RacerState\n"
                              "fingerprint, then finds what points at it.\n"
                              "Results go to the log. Run it while driving.");
    }

    if (const game::RacerSnapshot* me = local_racer()) {
        ImGui::Separator();
        ImGui::TextDisabled("Local player");
        ImGui::Text("pos:      %.1f  %.1f  %.1f", me->pos.x, me->pos.y, me->pos.z);
        ImGui::Text("speed:    %.1f", math::length(me->velocity));
        ImGui::Text("ang vel:  %.2f  %.2f  %.2f",
                    me->angVelocity.x, me->angVelocity.y, me->angVelocity.z);
        ImGui::Text("nitro:    %.0f%%  %s", me->nitroNorm * 100.f,
                    me->nitroActive ? "(firing)" : "");
    }
}
