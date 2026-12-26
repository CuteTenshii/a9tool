#include "car.h"
#include "../offsets.h"
#include "../utils/log.h"
#include "../utils/memory.h"

namespace {

// Three copies of one float, each masked with its own address and a per-run salt,
// so it can only be written by the game's encoder and must never be moved.
struct ProtectedFloat {
    uint32_t copies[3];
};

using GetVec3_t    = Vec3*(*)(uintptr_t car, Vec3* out);
using GetPointer_t = uintptr_t(*)(uintptr_t car);
using AddNitro_t   = void(*)(uintptr_t car, const ProtectedFloat* amount, int32_t source, float extra);
using Decode_t     = float(*)(const ProtectedFloat* in);
using Encode_t     = void(*)(ProtectedFloat* out, const float* in);

uintptr_t s_base = 0;

template<typename Fn>
Fn slot(uintptr_t car, uintptr_t offset) {
    return mem::read<Fn>(mem::read<uintptr_t>(car) + offset);
}

Vec3 get_vec3(uintptr_t car, uintptr_t offset) {
    Vec3 out{};
    slot<GetVec3_t>(car, offset)(car, &out);
    return out;
}

float decode(uintptr_t protected_float) {
    return reinterpret_cast<Decode_t>(s_base + offsets::PROTECTED_FLOAT_DECODE_RVA)(
        reinterpret_cast<const ProtectedFloat*>(protected_float));
}

} // namespace

void game::car::init(uintptr_t base) { s_base = base; }

uintptr_t game::car::from_racer(uintptr_t racer) {
    uintptr_t car = 0, vtable = 0, getter = 0;
    if (!mem::safe_read(racer + offsets::RACER_CAR, &car, sizeof(car)) || !car ||
        !mem::safe_read(car, &vtable, sizeof(vtable)) ||
        !mem::safe_read(vtable + offsets::CAR_VT_POSITION, &getter, sizeof(getter)) ||
        !mem::is_executable_address(s_base, getter))
        return 0;
    return car;
}

Vec3 game::car::position(uintptr_t car) { return get_vec3(car, offsets::CAR_VT_POSITION); }
Vec3 game::car::velocity(uintptr_t car) { return get_vec3(car, offsets::CAR_VT_VELOCITY); }
Vec3 game::car::angular_velocity(uintptr_t car) {
    return get_vec3(car, offsets::CAR_VT_ANG_VELOCITY);
}

game::car::Nitro game::car::nitro(uintptr_t car) {
    const uintptr_t max   = slot<GetPointer_t>(car, offsets::CAR_VT_NITRO_MAX)(car);
    const uintptr_t state = slot<GetPointer_t>(car, offsets::CAR_VT_NITRO_STATE)(car);
    if (!max || !state) return {};
    return { decode(state + offsets::NITRO_STATE_POINTS), decode(max),
             mem::read<uint8_t>(state + offsets::NITRO_STATE_FIRING) != 0 };
}

void game::car::add_nitro(uintptr_t car, float points) {
    ProtectedFloat amount;
    reinterpret_cast<Encode_t>(s_base + offsets::PROTECTED_FLOAT_ENCODE_RVA)(&amount, &points);
    // Source 0 is what the game's own GainNitroPoints script binding passes.
    slot<AddNitro_t>(car, offsets::CAR_VT_NITRO_GAIN)(car, &amount, 0, 0.0f);
}

uintptr_t game::car::physics(uintptr_t car) {
    if (mem::read<uintptr_t>(car) != s_base + offsets::CAR_VTABLE_RVA) return 0;

    uintptr_t holder = car - offsets::CAR_PHYSICS_BACK;
    uintptr_t iface = 0, vtable = 0;
    // The car usually owns a forwarding wrapper around the physics that simulates it.
    for (int hop = 0; hop < 3; ++hop) {
        uintptr_t view = 0, vbtable = 0;
        int32_t   displacement = 0;
        if (!mem::safe_read(holder, &view, sizeof(view)) || !view ||
            !mem::safe_read(view + 8, &vbtable, sizeof(vbtable)) ||
            !mem::safe_read(vbtable + offsets::PHYSICS_VBTABLE_ENTRY, &displacement,
                            sizeof(displacement)))
            return 0;
        iface = view + 8 + displacement;
        if (!mem::safe_read(iface, &vtable, sizeof(vtable))) return 0;
        if (vtable == s_base + offsets::PHYSICS_VTABLE_RVA)
            return iface - offsets::PHYSICS_IFACE_OFFSET;
        if (vtable != s_base + offsets::PHYSICS_WRAPPER_VTABLE_RVA) break;
        holder = iface - offsets::PHYSICS_WRAPPER_BACK;
    }

    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        logger::write("[car] physics interface %p has an unexpected vtable %p\n",
                      reinterpret_cast<void*>(iface), reinterpret_cast<void*>(vtable));
    }
    return 0;
}
