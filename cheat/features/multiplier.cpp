#include "multiplier.h"
#include "notify.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <cstdio>
#include <string>

bool features::multiplier::enabled = false;

namespace {

using PanelShown_t  = void(*)(uint8_t* screen);
using ClaimResult_t = void(*)(uint8_t* screen, bool claimed);
using CanClaim_t    = bool(*)(uint8_t* screen);
using Click_t       = void(*)(uint8_t* button);
using EmitFloat_t   = void(*)(void* signal, const float* value);

PanelShown_t  o_panel_shown  = nullptr;
ClaimResult_t o_claim_result = nullptr;
CanClaim_t    s_can_claim    = nullptr;
Click_t       s_click        = nullptr;
EmitFloat_t   s_emit_float   = nullptr;
uintptr_t     s_base         = 0;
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

bool has_vtable(const uint8_t* object, uintptr_t vtable_rva) {
    return object && field<uintptr_t>(object, 0) == s_base + vtable_rva;
}

// The panel reads the multiplier from the needle's position when CLAIM is clicked.
void aim_at_best_segment(const uint8_t* panel) {
    if (!has_vtable(panel, offsets::GAUGE_PANEL_VTABLE_RVA)) {
        logger::write("[multiplier] this offer has no needle (panel vt=+0x%llx)\n",
                      static_cast<unsigned long long>(field<uintptr_t>(panel, 0) - s_base));
        return;
    }
    uint8_t* gauge = field<uint8_t*>(panel, offsets::GAUGE_PANEL_GAUGE);
    const uint8_t* config = has_vtable(gauge, offsets::GAUGE_VTABLE_RVA)
                          ? field<uint8_t*>(gauge, offsets::GAUGE_CONFIG) : nullptr;
    if (!s_emit_float || !config) {
        logger::write("[multiplier] the needle was left alone: its gauge is not usable\n");
        return;
    }

    mem::vcall<void>(gauge, offsets::GAUGE_VT_STOP);
    const uintptr_t needle = reinterpret_cast<uintptr_t>(gauge) + offsets::GAUGE_NEEDLE;
    const uintptr_t begin  = field<uintptr_t>(config, offsets::GAUGE_SEGMENTS);
    const uintptr_t end    = field<uintptr_t>(config, offsets::GAUGE_SEGMENTS + sizeof(uintptr_t));

    const float   stopped_at = mem::read<float>(needle);
    const int32_t stopped_on = mem::vcall<int32_t>(gauge, offsets::GAUGE_VT_MULTIPLIER);
    float   best_position = stopped_at;
    int32_t best          = 0;
    float   segment_start = 0.0f;
    for (uintptr_t segment = begin; segment < end; segment += offsets::GAUGE_SEGMENT_STRIDE) {
        const float size   = mem::read<float>(segment + offsets::GAUGE_SEGMENT_SIZE);
        const float middle = segment_start + size * 0.5f;
        segment_start += size;
        mem::write<float>(needle, middle);
        const int32_t multiplier = mem::vcall<int32_t>(gauge, offsets::GAUGE_VT_MULTIPLIER);
        if (multiplier > best) {
            best          = multiplier;
            best_position = middle;
        }
    }
    mem::write<float>(needle, best_position);
    s_emit_float(gauge + offsets::GAUGE_MOVED, &best_position);
    logger::write("[multiplier] needle moved from %.2f (x%d) to %.2f (x%d)\n",
                  stopped_at, stopped_on, best_position, best);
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
    aim_at_best_segment(panel);
    s_click(button);
}

std::string with_thousands_separators(int32_t amount) {
    std::string text = std::to_string(amount);
    for (size_t digits = 3; digits < text.size(); digits += 4)
        text.insert(text.size() - digits, 1, ',');
    return text;
}

void notify_claimed(int32_t bonus) {
    char detail[48];
    if (bonus > 0)
        snprintf(detail, sizeof(detail), "+%s credits", with_thousands_separators(bonus).c_str());
    features::notify::push(features::notify::Kind::Info, "Credits multiplier claimed",
                           bonus > 0 ? detail : nullptr);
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
    const int32_t bonus = claimed ? field<int32_t>(screen, offsets::ENDRACE_BONUS_CREDITS) : 0;
    if (claimed) logger::write("[multiplier] claimed, %d extra credits\n", bonus);
    else         logger::write("[multiplier] not claimed\n");
    if (claimed && s_claiming) notify_claimed(bonus);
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
    s_base      = base;
    if (offsets::EMIT_FLOAT_RVA && mem::is_executable_address(base, base + offsets::EMIT_FLOAT_RVA))
        s_emit_float = reinterpret_cast<EmitFloat_t>(base + offsets::EMIT_FLOAT_RVA);

    s_hooked = hook::create("offer_panel_shown", base, offsets::ENDRACE_PANEL_SHOWN_RVA,
                            hk_panel_shown, &o_panel_shown);
    hook::create("offer_claim_result", base, offsets::ENDRACE_CLAIM_RESULT_RVA,
                 hk_claim_result, &o_claim_result);
}

bool features::multiplier::claiming() { return s_claiming; }

bool features::multiplier::available() { return s_hooked; }
