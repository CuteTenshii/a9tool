#include "features.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>

bool features::car_names::always_enabled = false;

namespace {

using UpdateHud_t  = void(*)(uintptr_t hud);
using SetVisible_t = void(*)(void* tag_view, bool visible);
using SetOpacity_t = void(*)(void* tag_widget, const float* opacity);

// More than the cars in any race.
constexpr size_t kMaxTags = 32;

UpdateHud_t  o_update_hud  = nullptr;
SetVisible_t o_set_visible = nullptr;
SetOpacity_t o_set_opacity = nullptr;
bool         s_hooked      = false;

// Tags to keep on during the HUD update that is running. Only the game's main thread uses them.
void*  s_forced[kMaxTags] = {};
size_t s_forced_count     = 0;

// One of an object's interfaces; their offsets are in the virtual base table at +8.
void* interface_of(uintptr_t object, uintptr_t entry) {
    const uintptr_t bases = object + offsets::HUD_OBJECT_BASES;
    return reinterpret_cast<void*>(bases + mem::read<int32_t>(mem::read<uintptr_t>(bases) + entry));
}

void* own_car(uintptr_t hud) {
    void* const holder = mem::read<void*>(hud + offsets::HUD_LOCAL_PLAYER);
    uintptr_t   player = 0;
    mem::vcall<void*>(holder, offsets::LOCAL_PLAYER_VT_GET, &player);
    return player ? interface_of(player, offsets::PLAYER_CAR_ENTRY) : nullptr;
}

// The game's own conditions, without its limits on the distance and the position in the race.
size_t collect_forced(uintptr_t hud) {
    if (!mem::read<bool>(hud + offsets::HUD_TAGS_ALLOWED)) return 0;
    void* const race =
        interface_of(mem::read<uintptr_t>(hud + offsets::HUD_RACE), offsets::RACE_VIEW_ENTRY);
    if (mem::vcall<int32_t>(race, offsets::RACE_VIEW_VT_STATE) != offsets::RACE_VIEW_RUNNING)
        return 0;

    void* const     cars  = mem::vcall<void*>(race, offsets::RACE_VIEW_VT_CARS);
    void* const     own   = own_car(hud);
    const uintptr_t first = mem::read<uintptr_t>(hud + offsets::HUD_TAGS);
    const uintptr_t last  = mem::read<uintptr_t>(hud + offsets::HUD_TAGS + sizeof(uintptr_t));
    const size_t    tags  = std::min<size_t>((last - first) / sizeof(uintptr_t), kMaxTags);

    size_t count = 0;
    for (size_t i = 0; i < tags; ++i) {
        void* car = nullptr;
        mem::vcall<void*>(cars, offsets::CAR_LIST_VT_AT, &car, i);
        if (!car || car == own || !mem::vcall<bool>(car, offsets::TAGGED_CAR_VT_SHOWN) ||
            mem::vcall<bool>(car, offsets::TAGGED_CAR_VT_HIDDEN))
            continue;
        s_forced[count++] = interface_of(mem::read<uintptr_t>(first + i * sizeof(uintptr_t)),
                                         offsets::TAG_VIEW_ENTRY);
    }
    return count;
}

void hk_update_hud(uintptr_t hud) {
    hookguard::Scope guard;
    static size_t    s_last_count = 0;
    s_forced_count = features::car_names::always_enabled ? collect_forced(hud) : 0;
    if (s_forced_count && !s_last_count)
        logger::write("[car names] keeping %u names on\n",
                      static_cast<unsigned>(s_forced_count));
    s_last_count = s_forced_count;
    o_update_hud(hud);
    s_forced_count = 0;
}

void hk_set_visible(void* tag_view, bool visible) {
    hookguard::Scope guard;
    void** const end = s_forced + s_forced_count;
    o_set_visible(tag_view, visible || std::find(s_forced, end, tag_view) != end);
}

void hk_set_opacity(void* tag_widget, const float* opacity) {
    hookguard::Scope guard;
    const float opaque = 1.0f;
    o_set_opacity(tag_widget, features::car_names::always_enabled ? &opaque : opacity);
}

} // namespace

void features::car_names::install_hook(uintptr_t base) {
    s_hooked = hook::create("set_tag_visible", base, offsets::SET_TAG_VISIBLE_RVA, hk_set_visible,
                            &o_set_visible) &&
               hook::create("set_tag_opacity", base, offsets::SET_TAG_OPACITY_RVA, hk_set_opacity,
                            &o_set_opacity) &&
               hook::create("update_tags", base, offsets::UPDATE_TAGS_RVA, hk_update_hud,
                            &o_update_hud);
}

bool features::car_names::available() { return s_hooked; }
