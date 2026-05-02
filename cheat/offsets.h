#pragma once
#include <cstdint>

namespace offsets {

    // ---- RVAs (relative to GetModuleHandleA(nullptr)) ----
    // sub_1448c7c80: called once after Race construction
    // arg1 = race_object + 0x4c0  →  race_object = arg1 - 0x4c0
    constexpr uintptr_t RACE_SETUP_RVA    = 0x48c7c80;

    // sub_1448caef0: per-frame Race::Update — iterates all racers, fires regardless of recording state
    // arg1 = Race*, arg2 = float* deltaTime, arg3 = ?
    // Racer vector at *(race+0x148)..*(race+0x150); entity = *(*rsi+8)
    constexpr uintptr_t RACE_UPDATE_RVA = 0x48caef0;

    // ---- Race object ----
    constexpr uintptr_t RACE_SCRIPTING_ACTOR = 0x118; // *(race + 0x118) = scripting actor

    // ---- Racer vector (offsets from scripting actor pointer value) ----
    constexpr ptrdiff_t RACER_VEC_START  = -0x3c0; // *(race_actor + RACER_VEC_START) = void** begin
    constexpr ptrdiff_t RACER_VEC_END    = -0x3b8; // *(race_actor + RACER_VEC_END)   = void** end

    // ---- Per-Racer object ----
    constexpr uintptr_t RACER_ENTITY     = 0x50;   // *(racer + 0x50) = entity pointer

    // ---- RacerState field offsets (relative to live RacerState* == arg3 in hk_car_tick) ----
    constexpr uintptr_t RS_NITRO_NORM       = 0x04; // float normalizedNitroPoints  [0..1]
    constexpr uintptr_t RS_IS_INVULNERABLE  = 0x14; // bool  isInvulnerable
    constexpr uintptr_t RS_POSITION         = 0x28; // float[3] world position  x,y,z
    constexpr uintptr_t RS_ROTATION         = 0x34; // float[4] quaternion      w,x,y,z
    constexpr uintptr_t RS_INPUT_THROTTLE   = 0x44; // float inputThrottle
    constexpr uintptr_t RS_INPUT_STEERING   = 0x48; // float inputSteering
    constexpr uintptr_t RS_VELOCITY         = 0x64; // float[3] optLinearVelocity  x,y,z
    constexpr uintptr_t RS_ANG_VELOCITY     = 0x74; // float[3] optAngularVelocity x,y,z

    // ---- pB (boost/nitro manager) field offsets ----
    // sub_14490ACB0 = pB->vtable[3]: called every Race::Update frame
    constexpr uintptr_t PB_NITRO_ACTIVE     = 0x72; // byte: 1 = nitro currently firing
    constexpr uintptr_t PB_DISCHARGE_TIMER  = 0xc0; // float: += deltaTime while active; deactivates when >= threshold
    constexpr uintptr_t PB_DISCHARGE_GATE   = 0xc8; // int:   gate flag for discharge path
    constexpr uintptr_t PB_RECHARGE_TIMER   = 0xa0; // float: += deltaTime while inactive; activates when >= threshold
    constexpr uintptr_t PB_RECHARGE_GATE    = 0xa8; // int:   gate flag for recharge path

    // sub_14490ab10(pB, state, ...): 1=activate, 0=deactivate, 3=depleted
    constexpr uintptr_t NITRO_ACTIVATE_RVA  = 0x490ab10;

    // ---- Tokens (premium currency) ----
    // Pointer chain: *(base + APP_MGR_RVA) → AppManager
    //   *(AppManager + PROFILE_MGR_OFF)      → ProfileManager
    //   *(ProfileManager + PROFILE_OBJ_OFF)  → ProfileStruct
    //   *(ProfileStruct + TOKENS_FIELD_OFF)  = int32_t token count
    constexpr uintptr_t TOKENS_APP_MGR_RVA      = 0x6e8e4a0; // data_146e8e4a0: global → AppManager*
    constexpr uintptr_t TOKENS_PROFILE_MGR_OFF  = 0x178;     // AppManager → ProfileManager*
    constexpr uintptr_t TOKENS_PROFILE_OBJ_OFF  = 0xe38;     // ProfileManager → ProfileStruct*
    constexpr uintptr_t TOKENS_FIELD_OFF         = 0x18;     // int32_t token count in ProfileStruct

    // ---- Per-racer local-player detection ----
    // pA+0x20: value 3 = local player, 1 = AI
    constexpr uintptr_t PA_PLAYER_IDX       = 0x20;

} // namespace offsets
