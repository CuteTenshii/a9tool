#include "collectible.h"
#include "../offsets.h"
#include "../utils/memory.h"

namespace {

using GetType_t = uint8_t(*)(uintptr_t object);

uintptr_t s_base = 0;

uintptr_t logic_of(uintptr_t collectible) {
    return mem::read<uintptr_t>(collectible + offsets::COLLECTIBLE_LOGIC);
}

// The logic's interface and the definitions of collectibles both start with this getter.
bool type_of(uintptr_t object, uint8_t& type) {
    uintptr_t vtable = 0, getter = 0;
    if (!object || !mem::safe_read(object, &vtable, sizeof(vtable)) ||
        !mem::safe_read(vtable, &getter, sizeof(getter)) ||
        !mem::is_executable_address(s_base, getter))
        return false;
    type = reinterpret_cast<GetType_t>(getter)(object);
    return true;
}

} // namespace

void game::collectible::init(uintptr_t base) { s_base = base; }

bool game::collectible::placeholder(uintptr_t collectible, Placeholder& out) {
    uintptr_t logic = 0, effect = 0, definition = 0;
    if (!mem::safe_read(collectible + offsets::COLLECTIBLE_LOGIC, &logic, sizeof(logic)) ||
        !logic ||
        !mem::has_vtable(reinterpret_cast<void*>(logic + offsets::COLLECTIBLE_LOGIC_IFACE),
                         s_base + offsets::COLLECTIBLE_LOGIC_IFACE_VTABLE_RVA) ||
        !mem::safe_read(collectible + offsets::COLLECTIBLE_EFFECT, &effect, sizeof(effect)) ||
        !effect ||
        !mem::safe_read(effect + offsets::COLLECTIBLE_EFFECT_DEFINITION, &definition,
                        sizeof(definition)))
        return false;
    return type_of(logic + offsets::COLLECTIBLE_LOGIC_IFACE, out.type) &&
           out.type >= offsets::COLLECTIBLE_FIRST_PLACEHOLDER &&
           out.type <= offsets::COLLECTIBLE_LAST_PLACEHOLDER && type_of(definition, out.item);
}

Vec3 game::collectible::position(uintptr_t collectible) {
    return mem::read<Vec3>(collectible + offsets::COLLECTIBLE_POSITION);
}

bool game::collectible::can_be_picked_up(uintptr_t collectible) {
    return mem::read<uint8_t>(logic_of(collectible) + offsets::COLLECTIBLE_LOGIC_AVAILABLE) != 0;
}

bool game::collectible::picked_up(uintptr_t collectible) {
    return mem::read<uint8_t>(logic_of(collectible) + offsets::COLLECTIBLE_LOGIC_PICKED_UP) != 0;
}
