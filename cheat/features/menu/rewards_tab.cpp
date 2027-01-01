#include "sections.h"
#include "../ads_block.h"
#include "../car_assembly.h"
#include "../car_unlock.h"
#include "../claims.h"
#include "../collector.h"
#include "../garage.h"
#include "../map_rewards.h"
#include "../multiplier.h"
#include "../packs.h"
#include "../season.h"
#include "../star_up.h"
#include <imgui.h>

void features::menu::rewards_tab(bool& changed) {
    ImGui::BeginDisabled(!features::claims::available());
    changed |= ImGui::Checkbox("Auto-claim daily goals and challenges",
                               &features::claims::enabled);
    ImGui::SetItemTooltip("Claims the rewards you have earned when the main menu\n"
                          "opens or refreshes. The reward screen is skipped.");
    ImGui::EndDisabled();
    if (!features::claims::available())
        ImGui::TextDisabled("Auto-claim: not available on this game build");
    ImGui::BeginDisabled(!features::multiplier::available());
    changed |= ImGui::Checkbox("Auto-claim credits multiplier",
                               &features::multiplier::enabled);
    ImGui::SetItemTooltip("Claims the \"multiply your credits\" offer after each race,\n"
                          "with the needle on the highest multiplier.\n"
                          "Every claim uses one of the offers you have left.");
    ImGui::EndDisabled();
    if (!features::multiplier::available())
        ImGui::TextDisabled("Credits multiplier: not available on this game build");
    ImGui::BeginDisabled(!features::ads_block::available());
    changed |= ImGui::Checkbox("Ignore linked ads platform",
                               &features::ads_block::ignore_enabled);
    ImGui::SetItemTooltip("Skips the \"Free Bonus Credits unavailable\" block, so the\n"
                          "credits multiplier, Bonus Packs and fuel refills can be\n"
                          "claimed. The server can still refuse them.");
    ImGui::EndDisabled();
    if (!features::ads_block::available())
        ImGui::TextDisabled("Linked ads platform: not available on this game build");
    ImGui::BeginDisabled(!features::packs::available());
    changed |= ImGui::Checkbox("Auto-claim card packs", &features::packs::card_enabled);
    ImGui::SetItemTooltip("Claims the Premium Pack when it is free, and the Bonus Packs\n"
                          "you have left, when the main menu opens or refreshes.\n"
                          "Never spends tokens. The opening animation is skipped.");
    changed |= ImGui::Checkbox("Auto-claim free pack", &features::packs::free_enabled);
    ImGui::SetItemTooltip("Claims the Classic Pack when its timer has run out and the\n"
                          "main menu opens or refreshes. The opening animation is\n"
                          "skipped.");
    changed |= ImGui::Checkbox("Auto-claim VIP pack", &features::packs::vip_enabled);
    ImGui::SetItemTooltip("Claims the free daily pack of your VIP level when its timer has\n"
                          "run out and the main menu opens or refreshes. The opening\n"
                          "animation is skipped.");
    ImGui::EndDisabled();
    if (!features::packs::available())
        ImGui::TextDisabled("Card packs: not available on this game build");
    else if (features::garage::enabled &&
             (features::packs::card_enabled || features::packs::free_enabled))
        ImGui::TextDisabled("Card packs: paused while the garage level is spoofed");
    ImGui::BeginDisabled(!features::season::available());
    changed |= ImGui::Checkbox("Auto-claim Legend Season", &features::season::enabled);
    ImGui::SetItemTooltip("Claims the tier rewards you have reached when the main menu\n"
                          "opens or refreshes, like the CLAIM NOW button, and skips\n"
                          "the \"tier unlocked\" popup. Never buys tiers.");
    changed |= ImGui::Checkbox("Auto-claim event passes",
                               &features::season::event_passes_enabled);
    ImGui::SetItemTooltip("The same for the passes of special events. Claims when the\n"
                          "main menu or an event's page opens. Never buys a pass or\n"
                          "tiers.");
    changed |= ImGui::Checkbox("Auto-claim season missions",
                               &features::season::missions_enabled);
    ImGui::SetItemTooltip("Claims the Legend Season's reward for each completed mission\n"
                          "episode, and the one for completing all of them, when the\n"
                          "main menu opens or refreshes.");
    ImGui::EndDisabled();
    if (!features::season::available())
        ImGui::TextDisabled("Legend Season and event passes: not available on this game build");
    ImGui::BeginDisabled(!features::collector::available());
    changed |= ImGui::Checkbox("Auto-claim collector rewards", &features::collector::enabled);
    ImGui::SetItemTooltip("Claims the rewards special events give for completed\n"
                          "conditions, like the CLAIM REWARDS button, when the main\n"
                          "menu or the event's page opens.");
    ImGui::EndDisabled();
    if (!features::collector::available())
        ImGui::TextDisabled("Collector rewards: not available on this game build");
    ImGui::BeginDisabled(!features::map_rewards::available());
    changed |= ImGui::Checkbox("Auto-claim career map rewards",
                               &features::map_rewards::enabled);
    ImGui::SetItemTooltip("Claims the unlocked rewards between the events of the career\n"
                          "map, such as \"10 Tokens\", when the main menu opens or\n"
                          "refreshes. Locked ones are left alone.");
    ImGui::EndDisabled();
    if (!features::map_rewards::available())
        ImGui::TextDisabled("Career map rewards: not available on this game build");
    ImGui::BeginDisabled(!features::car_unlock::available());
    changed |= ImGui::Checkbox("Auto-unlock cars", &features::car_unlock::enabled);
    ImGui::SetItemTooltip("Unlocks new cars when the main menu opens or refreshes and you\n"
                          "have all their blueprints, like the UNLOCK CAR button.\n"
                          "Cars sold for credits or tokens and cars built from parts are\n"
                          "left alone.\n"
                          "Also skips the \"You have enough blueprints\" screen for them.");
    ImGui::EndDisabled();
    if (!features::car_unlock::available())
        ImGui::TextDisabled("Car unlock: not available on this game build");
    ImGui::BeginDisabled(!features::car_assembly::available());
    changed |= ImGui::Checkbox("Auto-assemble cars", &features::car_assembly::enabled);
    ImGui::SetItemTooltip("Assembles cars built from parts, one part at a time, when the\n"
                          "main menu opens or refreshes and a part is ready, like the\n"
                          "ASSEMBLE button.\n"
                          "Also skips the \"Part ready to build\" screen.");
    ImGui::EndDisabled();
    if (!features::car_assembly::available())
        ImGui::TextDisabled("Car assembly: not available on this game build");
    ImGui::BeginDisabled(!features::star_up::available());
    changed |= ImGui::Checkbox("Auto-star up cars", &features::star_up::enabled);
    ImGui::SetItemTooltip("Gives your cars their next star when the main menu opens or\n"
                          "refreshes and they have enough blueprints, like the STAR UP\n"
                          "button. This uses up the blueprints and cannot be undone.\n"
                          "Never unlocks new cars.\n"
                          "Also skips the \"You have enough blueprints\" screen.");
    ImGui::EndDisabled();
    if (!features::star_up::available())
        ImGui::TextDisabled("Star up: not available on this game build");
    ImGui::Separator();
    auto_upgrade_section(changed);
}
