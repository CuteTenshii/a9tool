#include "features.h"
#include "../game/text.h"
#include "../offsets.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include "../utils/math.h"
#include <algorithm>
#include <cmath>
#include <string>

bool features::car_names::always_enabled   = false;
bool features::car_names::distance_enabled = false;

namespace {

using UpdateHud_t  = void(*)(uintptr_t hud);
using SetVisible_t = void(*)(void* tag_view, bool visible);
using SetOpacity_t = void(*)(void* tag_widget, const float* opacity);

// More than the cars in any race.
constexpr size_t kMaxTags = 32;
// Longer than any player name; stops a read of something that is not a text.
constexpr size_t kMaxNameLength = 127;
// Every new text is laid out again, and a number that changes every frame is hard to read.
constexpr ULONGLONG kDistanceIntervalMs = 100;
constexpr int       kNoDistance         = -1;

struct ShownDistance {
    void*     label  = nullptr;
    int       metres = kNoDistance;
    ULONGLONG time   = 0;
};

UpdateHud_t  o_update_hud  = nullptr;
SetVisible_t o_set_visible = nullptr;
SetOpacity_t o_set_opacity = nullptr;
uintptr_t    s_base        = 0;
bool         s_hooked      = false;
bool         s_can_write   = false;

// Tags to keep on during the HUD update that is running. Only the game's main thread uses them.
void*  s_forced[kMaxTags] = {};
size_t s_forced_count     = 0;

ShownDistance s_distances[kMaxTags];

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

void* race_of(uintptr_t hud) {
    return interface_of(mem::read<uintptr_t>(hud + offsets::HUD_RACE), offsets::RACE_VIEW_ENTRY);
}

void* car_at(void* cars, size_t index) {
    void* car = nullptr;
    mem::vcall<void*>(cars, offsets::CAR_LIST_VT_AT, &car, index);
    return car;
}

size_t tag_count(uintptr_t hud) {
    const uintptr_t first = mem::read<uintptr_t>(hud + offsets::HUD_TAGS);
    const uintptr_t last  = mem::read<uintptr_t>(hud + offsets::HUD_TAGS + sizeof(uintptr_t));
    return std::min<size_t>((last - first) / sizeof(uintptr_t), kMaxTags);
}

uintptr_t tag_at(uintptr_t hud, size_t index) {
    return mem::read<uintptr_t>(mem::read<uintptr_t>(hud + offsets::HUD_TAGS) +
                                index * sizeof(uintptr_t));
}

// The game's own conditions, without its limits on the distance and the position in the race.
size_t collect_forced(uintptr_t hud) {
    if (!mem::read<bool>(hud + offsets::HUD_TAGS_ALLOWED)) return 0;
    void* const race = race_of(hud);
    if (mem::vcall<int32_t>(race, offsets::RACE_VIEW_VT_STATE) != offsets::RACE_VIEW_RUNNING)
        return 0;

    void* const  cars = mem::vcall<void*>(race, offsets::RACE_VIEW_VT_CARS);
    void* const  own  = own_car(hud);
    const size_t tags = tag_count(hud);

    size_t count = 0;
    for (size_t i = 0; i < tags; ++i) {
        void* const car = car_at(cars, i);
        if (!car || car == own || !mem::vcall<bool>(car, offsets::TAGGED_CAR_VT_SHOWN) ||
            mem::vcall<bool>(car, offsets::TAGGED_CAR_VT_HIDDEN))
            continue;
        s_forced[count++] = interface_of(tag_at(hud, i), offsets::TAG_VIEW_ENTRY);
    }
    return count;
}

int metres_between(void* car, void* other) {
    Vec3 out_a{}, out_b{};
    const Vec3 a = *mem::vcall<const Vec3*>(car, offsets::TAGGED_CAR_VT_POSITION, &out_a);
    const Vec3 b = *mem::vcall<const Vec3*>(other, offsets::TAGGED_CAR_VT_POSITION, &out_b);
    return static_cast<int>(std::lround(std::hypot(a.x - b.x, a.y - b.y, a.z - b.z)));
}

// 0 for the tags that hold no player's name, such as a ghost's.
uintptr_t name_widget(uintptr_t tag) {
    const uintptr_t widget = mem::read<uintptr_t>(tag + offsets::TAG_WIDGET);
    const auto*     object = reinterpret_cast<const void*>(widget);
    for (const uintptr_t vtable : offsets::NAME_TAG_VTABLE_RVAS)
        if (mem::has_vtable(object, s_base + vtable)) return widget;
    return 0;
}

std::string player_name(uintptr_t widget) {
    const uintptr_t player = mem::read<uintptr_t>(widget + offsets::NAME_TAG_PLAYER);
    if (!player) return {};
    const auto* string = mem::vcall<const uintptr_t*>(
        interface_of(player, offsets::PLAYER_INFO_ENTRY), offsets::PLAYER_INFO_VT_NAME);
    return string && *string ? mem::read_string(*string + offsets::STRING_CHARS, kMaxNameLength)
                             : std::string();
}

void show_distance(uintptr_t tag, ShownDistance& shown, int metres) {
    const uintptr_t widget = name_widget(tag);
    const uintptr_t user_info =
        widget ? mem::read<uintptr_t>(widget + offsets::NAME_TAG_USER_INFO) : 0;
    void* const label =
        user_info ? mem::read<void*>(user_info + offsets::USER_INFO_NAME_LABEL) : nullptr;
    if (!label) return;

    const ULONGLONG now      = GetTickCount64();
    const bool      too_soon = metres != kNoDistance && now - shown.time < kDistanceIntervalMs;
    if (shown.label == label && (shown.metres == metres || too_soon)) return;
    // A label that never got a distance still has the game's own text.
    if (shown.label != label && metres == kNoDistance) return;

    const std::string name = player_name(widget);
    if (name.empty()) return;
    if (!shown.label) logger::write("[car names] first distance: %d m\n", metres);
    game::text::set_label(
        label, metres == kNoDistance ? name : name + "\n" + std::to_string(metres) + " m");
    shown = {label, metres, now};
}

void update_distances(uintptr_t hud) {
    static bool s_written = false;
    const bool  enabled   = features::car_names::distance_enabled;
    if (!s_can_write || (!enabled && !s_written)) return;

    void* const  cars = mem::vcall<void*>(race_of(hud), offsets::RACE_VIEW_VT_CARS);
    void* const  own  = own_car(hud);
    const size_t tags = tag_count(hud);
    for (size_t i = 0; own && i < tags; ++i) {
        void* const     car = car_at(cars, i);
        const uintptr_t tag = tag_at(hud, i);
        if (!car || car == own) continue;
        if (!enabled)
            show_distance(tag, s_distances[i], kNoDistance);
        else if (mem::vcall<bool>(interface_of(tag, offsets::TAG_VIEW_ENTRY),
                                  offsets::TAG_VIEW_VT_VISIBLE))
            show_distance(tag, s_distances[i], metres_between(car, own));
    }
    s_written = enabled;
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
    update_distances(hud);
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
    s_base      = base;
    s_can_write = game::text::can_set_labels(base);
    s_hooked = hook::create("set_tag_visible", base, offsets::SET_TAG_VISIBLE_RVA, hk_set_visible,
                            &o_set_visible) &&
               hook::create("set_tag_opacity", base, offsets::SET_TAG_OPACITY_RVA, hk_set_opacity,
                            &o_set_opacity) &&
               hook::create("update_tags", base, offsets::UPDATE_TAGS_RVA, hk_update_hud,
                            &o_update_hud);
}

bool features::car_names::available() { return s_hooked; }

bool features::car_names::distance_available() { return s_hooked && s_can_write; }
