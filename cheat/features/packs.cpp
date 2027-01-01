#include "packs.h"
#include "claim_request.h"
#include "claims.h"
#include "garage.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

bool features::packs::card_enabled = false;
bool features::packs::free_enabled = false;
bool features::packs::vip_enabled  = false;

namespace {

using namespace claim_request;
using mem::vcall;

struct LevelRef {
    uint16_t level;
    bool     set;
};

// Three optionals in the game's layout; all zero means none is given.
struct ClaimOptions {
    uint64_t words[4];
};

using BuyPack_t        = int64_t(*)(void* service, uint8_t box, int32_t count, uint8_t, uint8_t,
                                    const uint16_t*, void* callback);
using ClaimLevelPack_t = int64_t(*)(void* service, const LevelRef* level, int32_t count, void* callback);
using ClaimWithoutAd_t = int64_t(*)(void* service, uint8_t kind, ClaimOptions* options, void* callback);
using ClaimVipPack_t   = int64_t(*)(void* service, void* callback);
using PackReady_t      = bool(*)(void* pack);
using PackBox_t        = void*(*)(void* pack, void** out);

uintptr_t   s_base  = 0;
PackReady_t s_ready = nullptr;
PackBox_t   s_box   = nullptr;

Request s_premium("Premium Pack", features::claims::claim_ready);
Request s_bonus("Bonus Pack", features::claims::claim_ready);
Request s_classic("Classic Pack", features::claims::claim_ready);
Request s_vip("VIP Pack", features::claims::claim_ready);

Callback s_premium_callback(&s_premium);
Callback s_bonus_callback(&s_bonus);
Callback s_classic_callback(&s_classic);
Callback s_vip_callback(&s_vip);

// The service's method, or null when it is not the function the RVA was taken from.
template<typename Fn>
Fn service_method(void* service, uintptr_t slot, uintptr_t rva) {
    const uintptr_t vtable = mem::read<uintptr_t>(reinterpret_cast<uintptr_t>(service));
    if (mem::read<uintptr_t>(vtable + slot) != s_base + rva) {
        static bool s_logged = false;
        if (!s_logged) logger::write("[packs] claim service not recognised, packs skipped\n");
        s_logged = true;
        return nullptr;
    }
    return reinterpret_cast<Fn>(s_base + rva);
}

template<typename... Args>
uint16_t profile_value(void* profile, uintptr_t slot, Args... args) {
    uint16_t out = 0;
    return *vcall<const uint16_t*>(profile, slot, &out, args...);
}

bool tutorial_done(void* profile, int32_t id) {
    return vcall<int32_t>(profile, offsets::PROFILE_VT_TUTORIAL, id) != 0;
}

// Logs why a pack is or is not claimed, whenever that changes.
class StateLog {
public:
    template<typename... Args>
    void write(const char* format, Args... args) {
        char line[160];
        snprintf(line, sizeof(line), format, args...);
        if (strcmp(line, last_) == 0) return;
        strcpy(last_, line);
        logger::write("[packs] %s\n", line);
    }

private:
    char last_[160] = {};
};

StateLog s_premium_log;
StateLog s_bonus_log;
StateLog s_classic_log;
StateLog s_vip_log;

// Every garage level comes with one free Premium Pack; they are claimed in order.
void claim_premium(void* provider, void* packs, void* profile) {
    const bool     tutorial     = tutorial_done(profile, offsets::TUTORIAL_PREMIUM_PACK);
    const uint16_t garage_level = profile_value(profile, offsets::PROFILE_VT_GARAGE_LEVEL);
    const int      next         = profile_value(profile, offsets::PROFILE_VT_LAST_CLAIMED) + 1;
    uint16_t       level        = static_cast<uint16_t>(std::min<int>(garage_level, next));
    uint16_t       stage        = profile_value(profile, offsets::PROFILE_VT_STAGE, &level);
    const bool     claimed      = vcall<bool>(profile, offsets::PROFILE_VT_CLAIMED, &level, &stage);
    s_premium_log.write("Premium Pack: tutorial done=%d, garage level=%d, next free level=%d, claimed=%d",
                        tutorial, garage_level, next, claimed);
    if (!tutorial || level == 0 || claimed) return;

    void* pack = nullptr;
    vcall<void*>(packs, offsets::PACKS_VT_PREMIUM, &pack, &level, &stage);
    if (!pack) return;
    void* price = mem::read<void*>(reinterpret_cast<uintptr_t>(pack) + offsets::PREMIUM_PACK_PRICE);
    if (!price) return;

    void* service = get_object(services_of(provider), offsets::SERVICES_VT_PACKS);
    auto  claim   = service_method<ClaimLevelPack_t>(service, offsets::PACK_SERVICE_VT_LEVEL,
                                                     offsets::CLAIM_LEVEL_PACK_RVA);
    if (!claim || !s_premium.begin(level)) return;

    logger::write("[packs] claiming the free Premium Pack of garage level %d\n", level);
    const LevelRef ref{ level, true };
    CallbackRef    callback{ &s_premium_callback, {} };
    claim(service, &ref, vcall<int32_t>(price, offsets::PRICE_VT_COUNT), &callback);
}

void claim_bonus(void* provider, void* packs, bool ads_offered) {
    void*         allowance   = get_object(provider, offsets::PROVIDER_VT_ALLOWANCE);
    const bool    active      = vcall<bool>(allowance, offsets::ALLOWANCE_VT_ACTIVE);
    const bool    needs_popup = vcall<bool>(allowance, offsets::ALLOWANCE_VT_NEEDS_POPUP);
    const int32_t left        = vcall<int32_t>(allowance, offsets::ALLOWANCE_VT_LEFT,
                                               offsets::ALLOWANCE_BONUS_PACK);
    s_bonus_log.write("Bonus Pack: ad offered=%d, free claims on=%d, needs popup=%d, left=%d",
                      ads_offered, active, needs_popup, left);
    if (ads_offered || !active || needs_popup || left <= 0 ||
        !get_object(packs, offsets::PACKS_VT_BONUS))
        return;

    void* service = get_object(services_of(provider), offsets::SERVICES_VT_MISSIONS);
    auto  claim   = service_method<ClaimWithoutAd_t>(service, offsets::MISSIONS_SERVICE_VT_AD,
                                                     offsets::CLAIM_WITHOUT_AD_RVA);
    if (!claim || !s_bonus.begin(left)) return;

    logger::write("[packs] claiming a Bonus Pack, %d left\n", left);
    ClaimOptions options{};
    CallbackRef  callback{ &s_bonus_callback, {} };
    claim(service, offsets::ALLOWANCE_BONUS_PACK, &options, &callback);
}

void claim_classic(void* provider, void* packs, void* profile) {
    const bool tutorial = tutorial_done(profile, offsets::TUTORIAL_CLASSIC_PACK);
    void*      pack     = get_object(packs, offsets::PACKS_VT_CLASSIC);
    const bool ready    = pack && s_ready(pack);
    s_classic_log.write("Classic Pack: tutorial done=%d, timer over=%d", tutorial, ready);
    if (!tutorial || !ready) return;
    void* box = nullptr;
    s_box(pack, &box);
    if (!box) return;

    void* service = get_object(services_of(provider), offsets::SERVICES_VT_PACKS);
    auto  buy     = service_method<BuyPack_t>(service, offsets::PACK_SERVICE_VT_BUY,
                                              offsets::BUY_PACK_RVA);
    if (!buy) return;

    // The id getter belongs to the box's first virtual base, found through its vbtable.
    uint8_t*       bases = static_cast<uint8_t*>(box) + sizeof(void*);
    const int32_t* table = *reinterpret_cast<const int32_t* const*>(bases);
    const uint8_t  id    = vcall<uint8_t>(bases + table[1], offsets::BOX_VT_ID);
    if (!s_classic.begin(id)) return;

    logger::write("[packs] claiming the Classic Pack, box %d\n", id);
    // The same arguments the Classic Pack popup sends.
    const uint16_t no_level = 0;
    CallbackRef    callback{ &s_classic_callback, {} };
    buy(service, id, 1, 1, 0, &no_level, &callback);
}

void claim_vip(void* provider) {
    void* vip = get_object(provider, offsets::PROVIDER_VT_VIP);
    if (!mem::has_vtable(vip, s_base + offsets::VIP_VTABLE_RVA)) {
        s_vip_log.write("VIP Pack: not recognised, skipped");
        return;
    }
    const bool unlocked = vcall<bool>(vip, offsets::VIP_VT_PACK_UNLOCKED);
    const bool ready    = vcall<bool>(vip, offsets::VIP_VT_PACK_READY);
    s_vip_log.write("VIP Pack: unlocked=%d, timer over=%d", unlocked, ready);
    if (!unlocked || !ready) return;

    void* service = get_object(services_of(provider), offsets::SERVICES_VT_VIP);
    auto  claim   = service_method<ClaimVipPack_t>(service, offsets::VIP_SERVICE_VT_CLAIM,
                                                   offsets::CLAIM_VIP_PACK_RVA);
    if (!claim || !s_vip.begin(0)) return;

    logger::write("[packs] claiming the daily VIP Pack\n");
    CallbackRef callback{ &s_vip_callback, {} };
    claim(service, &callback);
}

} // namespace

void features::packs::init(uintptr_t base) {
    for (const uintptr_t rva : { offsets::BUY_PACK_RVA, offsets::CLAIM_LEVEL_PACK_RVA,
                                 offsets::CLAIM_WITHOUT_AD_RVA, offsets::CLASSIC_PACK_READY_RVA,
                                 offsets::CLASSIC_PACK_BOX_RVA }) {
        if (!rva || !mem::is_executable_address(base, base + rva)) {
            logger::write("[packs] no usable claim functions on this build\n");
            return;
        }
    }
    s_ready = reinterpret_cast<PackReady_t>(base + offsets::CLASSIC_PACK_READY_RVA);
    s_box   = reinterpret_cast<PackBox_t>(base + offsets::CLASSIC_PACK_BOX_RVA);
    s_base  = base;
}

void features::packs::claim_ready(void* provider, bool ads_offered) {
    if (!s_base) return;
    if (vip_enabled) claim_vip(provider);
    // Under a spoofed garage level the game would point at packs that were never earned.
    if ((!card_enabled && !free_enabled) || features::garage::enabled) return;

    void* packs   = get_object(provider, offsets::PROVIDER_VT_PACKS);
    void* profile = get_object(provider, offsets::PROVIDER_VT_PROFILE);
    if (!packs || !profile || vcall<bool>(packs, offsets::PACKS_VT_LOCKED)) return;

    if (card_enabled) {
        claim_premium(provider, packs, profile);
        claim_bonus(provider, packs, ads_offered);
    }
    if (free_enabled) claim_classic(provider, packs, profile);
}

bool features::packs::available() { return s_base != 0 && features::claims::available(); }
