#include "features.h"
#include "notify.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"

bool features::multiplier::enabled = false;

namespace {

using PanelShown_t  = void(*)(uint8_t* screen);
using ClaimResult_t = void(*)(uint8_t* screen, bool claimed);
using CanClaim_t    = bool(*)(uint8_t* screen);
using Click_t       = void(*)(uint8_t* button);

PanelShown_t  o_panel_shown  = nullptr;
ClaimResult_t o_claim_result = nullptr;
CanClaim_t    s_can_claim    = nullptr;
Click_t       s_click        = nullptr;
bool          s_hooked       = false;
bool          s_claiming     = false;   // so a claim you make yourself stays quiet

template<typename T>
T field(const uint8_t* object, uintptr_t offset) {
    return mem::read<T>(reinterpret_cast<uintptr_t>(object) + offset);
}

int32_t state_of(const uint8_t* screen) { return field<int32_t>(screen, offsets::ENDRACE_STATE); }

// The click handler answers these two cases with an animation or a popup, not a claim.
bool click_would_claim(const uint8_t* button) {
    void* connection = field<void*>(button, offsets::CLAIM_BUTTON_CONNECTION);
    void* allowance  = field<void*>(button, offsets::CLAIM_BUTTON_ALLOWANCE);
    return mem::vcall<int32_t>(connection, offsets::CONNECTION_VT_STATE) != offsets::CONNECTION_OFFLINE &&
           !mem::vcall<bool>(allowance, offsets::ALLOWANCE_VT_NEEDS_POPUP);
}

void claim(uint8_t* screen) {
    const uint8_t* panel = field<uint8_t*>(screen, offsets::ENDRACE_OFFER_PANEL);
    if (!panel || !s_can_claim(screen)) {
        logger::write("[multiplier] offer skipped: it needs an ad or none are left\n");
        return;
    }
    uint8_t* button = field<uint8_t*>(panel, offsets::OFFER_CLAIM_BUTTON);
    if (!button || !click_would_claim(button)) {
        logger::write("[multiplier] offer skipped: the button would not claim it\n");
        return;
    }
    logger::write("[multiplier] claiming the multiplied credits\n");
    s_claiming = true;
    s_click(button);
}

void hk_panel_shown(uint8_t* screen) {
    hookguard::Scope guard;
    const int32_t before = state_of(screen);
    s_claiming = false;
    o_panel_shown(screen);
    if (features::multiplier::enabled && before != offsets::ENDRACE_STATE_CLAIMABLE &&
        state_of(screen) == offsets::ENDRACE_STATE_CLAIMABLE)
        claim(screen);
}

void hk_claim_result(uint8_t* screen, bool claimed) {
    hookguard::Scope guard;
    logger::write("[multiplier] %s\n", claimed ? "claimed" : "not claimed");
    if (claimed && s_claiming)
        features::notify::push(features::notify::Kind::Info, "Credits multiplier claimed", nullptr);
    s_claiming = false;
    o_claim_result(screen, claimed);
}

} // namespace

void features::multiplier::install_hook(uintptr_t base) {
    if (!offsets::ENDRACE_CAN_CLAIM_RVA || !offsets::CLAIM_BUTTON_CLICK_RVA ||
        !mem::is_executable_address(base, base + offsets::ENDRACE_CAN_CLAIM_RVA) ||
        !mem::is_executable_address(base, base + offsets::CLAIM_BUTTON_CLICK_RVA)) {
        logger::write("[multiplier] no usable claim functions on this build\n");
        return;
    }
    s_can_claim = reinterpret_cast<CanClaim_t>(base + offsets::ENDRACE_CAN_CLAIM_RVA);
    s_click     = reinterpret_cast<Click_t>(base + offsets::CLAIM_BUTTON_CLICK_RVA);

    s_hooked = hook::create("offer_panel_shown", base, offsets::ENDRACE_PANEL_SHOWN_RVA,
                            hk_panel_shown, &o_panel_shown);
    hook::create("offer_claim_result", base, offsets::ENDRACE_CLAIM_RESULT_RVA,
                 hk_claim_result, &o_claim_result);
}

bool features::multiplier::claiming() { return s_claiming; }

bool features::multiplier::available() { return s_hooked; }
