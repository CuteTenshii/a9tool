#pragma once
#include <cstdint>

namespace offsets {

    // ---- Game build guard ----
    // Every address below is a hardcoded RVA for one specific build. Against any
    // other build they point into unrelated code, and hooking them kills the game
    // with no useful clue why. On startup the DLL logs the running image's
    // SizeOfImage and TimeDateStamp as a "[build]" line; paste them here and a
    // mismatch will refuse to install the game hooks instead of crashing.
    // Leave at 0 to skip the check (the executable-section check still runs).
    // Current build: Asphalt 9 Steam x64, linked 2026-07-23 16:37:54 UTC.
    // (Previous build was 0x07376000 / 0x69de672e, linked 2026-04-14.)
    constexpr uint32_t EXPECTED_SIZE_OF_IMAGE = 0x07866000;
    constexpr uint32_t EXPECTED_TIMESTAMP     = 0x6a624362;

    // AOB signatures, IDA style, used in preference to the RVA when non-empty so
    // the tool survives a game patch. Both of these are unique in .text at only
    // 16 bytes, so there is plenty of margin at the lengths used here.
    constexpr const char* RACE_UPDATE_PATTERN =
        "4C 8B DC 53 56 57 41 57 48 83 EC 78 49 89 6B D8 4C 8B FA 48 8B E9 4D 89 63 D0";
    constexpr const char* RACE_SETUP_PATTERN  = "";
    constexpr const char* CONN_SET_STATE_PATTERN =
        "4C 8B DC 55 41 54 41 56 41 57 49 8D AB 28 FF FF FF 48 81 EC B8 01 00 00";

    // ---- RVAs (relative to GetModuleHandleA(nullptr)) ----
    //
    // Re-derived for the 2026-07-23 build by taking each function's opening bytes
    // from the previous build and finding them in the new image. Anything that
    // could not be pinned down that way is left at 0, and the code that needs it
    // stands down rather than calling an address that is probably wrong.
    //
    // Called once after Race construction; arg1 = race_object + 0x4c0.
    // UNRESOLVED: the old prologue only matches the new image at 66%, so the
    // function changed. Only cost is that game::g_race stays null (Debug display).
    constexpr uintptr_t RACE_SETUP_RVA    = 0;   // was 0x48c7c80 on the 04-14 build

    // sub_1448caef0: per-frame Race::Update — iterates all racers, fires regardless of recording state
    // Verified prototype: int64_t(void* race, int64_t* deltaTicks)
    //   arg2 is an INTEGER tick delta, not a float in seconds:
    //     mov rax, qword [rdx] / add qword [rbx+0x2c8], rax
    //   The tick unit is not identified; features::speedhack logs the first value seen.
    // Racer vector at *(race+0x148)..*(race+0x150); entity = *(*rsi+8)
    // CONFIRMED on the new build: the first 320 bytes are 97.8% identical and
    // every encoding we depend on (the 0x148/0x150 loads, [rax+8], the 64-bit
    // delta load, [rbx+0x2c8]) is byte-for-byte present.
    constexpr uintptr_t RACE_UPDATE_RVA = 0x38bcb50;   // was 0x48caef0

    // ---- Race object ----
    constexpr uintptr_t RACE_SCRIPTING_ACTOR   = 0x118; // *(race + 0x118) = scripting actor
    constexpr uintptr_t RACE_RACER_VEC_BEGIN   = 0x148; // *(race + 0x148) = Racer** begin
    constexpr uintptr_t RACE_RACER_VEC_END     = 0x150; // *(race + 0x150) = Racer** end
    constexpr uintptr_t RACE_SEG_SOURCE        = 0x98;  // *(race + 0x98) = object whose vtable[19] yields the segment owner

    // ---- Racer vector (offsets from scripting actor pointer value) ----
    constexpr ptrdiff_t RACER_VEC_START  = -0x3c0; // *(race_actor + RACER_VEC_START) = void** begin
    constexpr ptrdiff_t RACER_VEC_END    = -0x3b8; // *(race_actor + RACER_VEC_END)   = void** end

    // ---- Per-Racer object: sub-object pointers ----
    constexpr uintptr_t RACER_ENTITY     = 0x08;   // *(racer + 0x08) = entity (holds RacerState fields)
    constexpr uintptr_t RACER_PA         = 0x10;   // *(racer + 0x10) = participant info (see PA_PLAYER_IDX)
    constexpr uintptr_t RACER_PB         = 0x18;   // *(racer + 0x18) = boost/nitro manager (see PB_*)
    constexpr uintptr_t RACER_PD         = 0x28;   // *(racer + 0x28) = nitro charge container (see PD_*)
    constexpr uintptr_t RACER_ENTITY_ALT = 0x50;   // legacy: second entity pointer, currently unused

    // ---- RacerState field offsets ----
    // CONFIRMED against sub_145e2f9a0, the state serialiser, which pairs each field
    // name with its address: `lea rax, [rel "isInvulnerable"]` / `lea rax, [r8+0x14]`.
    //
    // These are offsets into a RacerState, which is NOT *(racer + RACER_ENTITY):
    // Race::Update calls through that pointer (`mov rax,[rbx]` / `call [rax+0x48]`),
    // so its first 8 bytes are a vtable and cannot also hold the float at +0x04.
    // game::racer_state::resolve() locates the real struct at runtime by fingerprint.
    //
    // The full bool block runs +0x08..+0x18: isJumping, isLanding, isDrifting,
    // isBarrelRolling, isSpinning, isReversing, isFullyOnGround, isGeneratingSlipStream,
    // isConsumingSlipStream, isOverlappingWithGhost, isOverlappingWithNitroGhost,
    // isGainingNitroFromGhost, isInvulnerable, ...DueToLag, ...DueToRules,
    // isLogicEnabled, isPhysicsEnabled.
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

    // Verified prototype: int64_t(void* pB, int32_t state, float arg3 @ xmm1)
    //   state: 1=activate, 0=deactivate, 3=depleted. The third argument is a float
    //   in xmm1 whose meaning is unknown — calling this needs that pinned down first.
    constexpr uintptr_t NITRO_ACTIVATE_RVA  = 0x38fd730;   // was 0x490ab10

    // ---- pD (nitro charge container) field offsets ----
    constexpr uintptr_t PD_GUARD            = 0x1718; // uint32: non-zero once the charge system is live
    constexpr uintptr_t PD_CHARGE_ENC       = 0x171c; // encrypted float: current total charge
    constexpr uintptr_t PD_SUBOBJ_A         = 0x20;   // charge counter object; vtable[1](this,&0) = reset to full
    constexpr uintptr_t PD_SUBOBJ_B         = 0x50;   // second charge counter object, same protocol
    constexpr uintptr_t PD_CONFIG_CHAIN     = 0xf8;   // *(pD + 0xf8) -> start of the config-max lookup chain
    constexpr uintptr_t PD_CONFIG_MAX_ENC   = 0x14;   // encrypted float: config max, at the end of that chain

    // ---- Encrypted-value accessors ----
    // Two independent XOR/3-slot systems. Writing these fields directly trips the
    // game's tamper handler, so always go through the getter/setter pair.
    //
    // UNRESOLVED on the 2026-07-23 build. These are small template-generated
    // helpers, so the image holds many near-identical copies: byte similarity
    // picks a best candidate but cannot tell the right one from its siblings
    // (GetEncInt had an exact tie). Calling the wrong one corrupts an encrypted
    // field or faults, so they stay at 0 and infinite nitro stands down until
    // they are confirmed against a real analysis of the new binary.
    constexpr uintptr_t SET_ENC_FLOAT_RVA   = 0;  // was 0x2a2ec0  (best guess 0x367d20, gap of 3 bytes)
    constexpr uintptr_t GET_ENC_FLOAT_RVA   = 0;  // was 0x2b5a40  (best guess 0x2fab80, 87%, gap 123)
    constexpr uintptr_t GET_ENC_INT_RVA     = 0;  // was 0x238e80  (best guess 0x647cf0, exact tie)
    constexpr uintptr_t SET_ENC_INT_RVA     = 0x275000;  // was 0x23a6a0 (unique at 56 bytes)
    constexpr uintptr_t NITRO_MAX_TOTAL_RVA = 0x3614060; // was 0x4666cb0 (unique at 28 bytes)

    // Not called by the DLL, recorded because it is the source of truth for the
    // RS_* layout and the fastest way to re-derive it after a patch.
    constexpr uintptr_t RACER_STATE_SERIALISER_RVA = 0x37f38b0;  // was 0x5e2f9a0

    // ---- Tokens (premium currency) ----
    // Pointer chain: *(base + APP_MGR_RVA) → AppManager
    //   *(AppManager + PROFILE_MGR_OFF)      → ProfileManager
    //   *(ProfileManager + PROFILE_OBJ_OFF)  → ProfileStruct
    //   *(ProfileStruct + TOKENS_FIELD_OFF)  = int32_t token count
    // UNRESOLVED on the 2026-07-23 build: this is a .data address, not code, so
    // the prologue-matching trick does not apply - it has to be re-derived from
    // the instruction that references it. Tokens stand down until then.
    constexpr uintptr_t TOKENS_APP_MGR_RVA      = 0;         // was 0x6e8e4a0
    constexpr uintptr_t TOKENS_PROFILE_MGR_OFF  = 0x178;     // AppManager → ProfileManager*
    constexpr uintptr_t TOKENS_PROFILE_OBJ_OFF  = 0xe38;     // ProfileManager → ProfileStruct*
    constexpr uintptr_t TOKENS_FIELD_OFF         = 0x18;     // int32_t token count in ProfileStruct

    // ---- Connection state ----
    // sub_141e46310(this, newState) is the single setter every transition goes
    // through; the current value sits at this + CONN_STATE_FIELD. The enum names
    // come from the table at 0x1467ae7f8:
    //   "Online, Connecting, Busy, Offline, OfflineMode, Terminating"
    constexpr uintptr_t CONN_SET_STATE_RVA = 0x1e46310;
    constexpr uintptr_t CONN_STATE_FIELD   = 0x7bc;   // int32 on the connection manager

    constexpr int32_t CONN_ONLINE       = 0;
    constexpr int32_t CONN_CONNECTING   = 1;
    constexpr int32_t CONN_BUSY         = 2;
    constexpr int32_t CONN_OFFLINE      = 3;
    constexpr int32_t CONN_OFFLINE_MODE = 4;
    constexpr int32_t CONN_TERMINATING  = 5;

    // ---- Per-racer local-player detection ----
    // pA+0x20: value 3 = local player, 1 = AI
    constexpr uintptr_t PA_PLAYER_IDX       = 0x20;
    constexpr uint32_t  PA_PLAYER_IDX_LOCAL = 3;

} // namespace offsets
