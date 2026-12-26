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
    // Current build: Asphalt 9 Steam x64, linked 2026-12-14, delivered 2026-12-19.
    constexpr uint32_t EXPECTED_SIZE_OF_IMAGE = 0x072fe000;
    constexpr uint32_t EXPECTED_TIMESTAMP     = 0x6b20191d;

    // AOB signatures, IDA style, used in preference to the RVA when non-empty so
    // the tool survives a game patch. This one is unique in .text from 20 bytes up.
    constexpr const char* RACE_UPDATE_PATTERN =
        "40 55 53 57 41 56 48 8D 6C 24 C1 48 81 EC 98 00 00 00 4C 8B F2 48 89 B4 24 90 00 00 00 4C 89 7C 24 78";
    constexpr const char* RACE_SETUP_PATTERN  = "";

    // ---- RVAs (relative to GetModuleHandleA(nullptr)) ----
    //
    // Anything not pinned down with evidence stays 0, and the code that needs it
    // stands down rather than calling an address that is probably wrong.
    //
    // Called once after Race construction; arg1 = race_object + 0x4c0.
    // UNRESOLVED. Only cost is that game::g_race stays null (Debug display).
    constexpr uintptr_t RACE_SETUP_RVA    = 0;

    // Per-frame Race::Update — iterates all racers, fires regardless of recording
    // state. int64_t(void* race, int64_t* deltaTicks): arg2 is an INTEGER tick
    // delta, not a float, accumulated into the racer entity's +0x2c8.
    // Microseconds, already derived from the race step's delta (see RACE_STEP_RVA).
    constexpr uintptr_t RACE_UPDATE_RVA = 0x46de0f0;

    // int64_t(mode, int64_t* delta_us): one race frame. Hands the delta to the physics
    // step (sub_1446bc850), the race logic and the timers.
    constexpr uintptr_t RACE_STEP_RVA = 0x5682d0;

    // ---- Race object ----
    constexpr uintptr_t RACE_SCRIPTING_ACTOR   = 0x118; // *(race + 0x118) = scripting actor (2026-07-23 value, unused)
    // Read from the Race::Update loop bounds.
    constexpr uintptr_t RACE_RACER_VEC_BEGIN   = 0x178; // *(race + 0x178) = Racer** begin
    constexpr uintptr_t RACE_RACER_VEC_END     = 0x180; // *(race + 0x180) = Racer** end
    // The HUD nitro sum reads *(race + 0x98) and calls
    // its vt[0x13] to get the segment owner, the same hop nitro_segments_refill uses.
    constexpr uintptr_t RACE_SEG_SOURCE        = 0x98;

    // ---- Racer vector (offsets from scripting actor pointer value) ----
    constexpr ptrdiff_t RACER_VEC_START  = -0x3c0; // *(race_actor + RACER_VEC_START) = void** begin
    constexpr ptrdiff_t RACER_VEC_END    = -0x3b8; // *(race_actor + RACER_VEC_END)   = void** end

    // ---- Per-Racer object: sub-object pointers ----
    // Decoded from the Race::Update walk (sub_1446de0f0):
    // the vector holds wrapper objects; the polymorphic racer (tick accumulator at
    // +0x2c8, vt[0x48]/vt[0x58]/vt[0x78] calls) is *(elem + 0x08). Live slots:
    // +0x10 updated each frame via its vt[2], +0x18 = pB (vt[3] called with the
    // frame delta), +0x28 = pD (sub_1446c2360(pD,&delta) each frame),
    // +0x20 queried by a magic-constant handle (0xcda9090ec3ef883f),
    // +0x38 updated via its vt[0xe], +0x40 holds a config chain (same shape as
    // PD_CONFIG_CHAIN), +0x50 second entity whose vt[0x40] gates the depletion
    // path. PA is pinned back at +0x10: the slot is confirmed live, and the pidx
    // semantics (pA+0x20 == 3 for the local player) re-verify live via the
    // "[race] racer[i] pA=... pidx=..." log line.
    constexpr uintptr_t RACER_ENTITY     = 0x08;   // *(elem + 0x08) = racer object (accumulator +0x2c8)
    constexpr uintptr_t RACER_PA         = 0x10;   // *(elem + 0x10) = participant-info object (see PA_PLAYER_IDX)
    constexpr uintptr_t RACER_PB         = 0x18;   // *(elem + 0x18) = boost/nitro manager (see PB_*)
    constexpr uintptr_t RACER_P20        = 0x20;   // *(elem + 0x20) = handle-queried object
    constexpr uintptr_t RACER_PD         = 0x28;   // *(elem + 0x28) = nitro charge container (see PD_*)
    constexpr uintptr_t RACER_P38        = 0x38;   // *(elem + 0x38) = updated each frame via its vt[0xe]
    constexpr uintptr_t RACER_P40        = 0x40;   // *(elem + 0x40) = nitro config-chain holder
    constexpr uintptr_t RACER_ENTITY_ALT = 0x50;   // *(elem + 0x50) = second entity (depletion path gate)

    // ---- RacerState field offsets ----
    // CONFIRMED against sub_14463a1d0, the state serialiser, which pairs each field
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
    // pB itself (elem + 0x18) is confirmed live. These FIELD offsets are 2026-07-23
    // values that were not re-derived: the discharge cycle lives in pD, so
    // nitro_hold_full writes none of them and PB_NITRO_ACTIVE is display-only.
    constexpr uintptr_t PB_NITRO_ACTIVE     = 0x72; // byte: 1 = nitro currently firing (display-only read)
    constexpr uintptr_t PB_DISCHARGE_TIMER  = 0xc0; // 2026-07-23 values, unused by the nitro hold
    constexpr uintptr_t PB_DISCHARGE_GATE   = 0xc8;
    constexpr uintptr_t PB_RECHARGE_TIMER   = 0xa0;
    constexpr uintptr_t PB_RECHARGE_GATE    = 0xa8;

    // int64_t(void* pB, int32_t state, float @ xmm1): 1=on, 0=off, 3=depleted;
    // third arg unidentified. UNRESOLVED, and not called by the DLL.
    constexpr uintptr_t NITRO_ACTIVATE_RVA  = 0;

    // ---- pD (nitro charge container) field offsets ----
    // Decoded from the charge-update path itself:
    //   sub_1446c1fd0 (pD, &delta) — the per-frame charge update: bails when
    //       +0x180c is zero, ticks the +0x10/+0x58 timers, gains charge, and
    //       depletes the +0x50 counter through its vt[5] (depleted event when
    //       the counter passes 5,000,000);
    //   sub_1446c52d0 (pD) — the on-activation refill: resets the +0x20 and
    //       +0x50 counters via their vt[1], snaps the encrypted charge (+0x1810)
    //       to the config max read through the +0xf8 chain, copies the
    //       per-segment config maxes into the per-segment charges with the int
    //       accessor pair (PD_INT_PAIRS), and zeroes +0x1900.
    // The cheat mirrors the activation refill every frame, so depletion never
    // persists. Every offset here comes from those two functions.
    constexpr uintptr_t PD_GUARD            = 0x180c; // gate: the charge update returns when zero
    constexpr uintptr_t PD_CHARGE_ENC        = 0x1810; // encrypted float: current nitro charge
    constexpr uintptr_t PD_SUBOBJ_A         = 0x50;   // charge counter: vt[1](this,&v) sets, vt[5] depletes
    constexpr uintptr_t PD_SUBOBJ_B          = 0x20;   // second counter, reset via vt[1](this,&0)
    constexpr uintptr_t PD_CONFIG_CHAIN      = 0xf8;   // root=*(pD+0xf8); X=*(root+8); disp=*(X+0x1c); cfg=root+8+disp
    constexpr uintptr_t PD_CONFIG_VT_SLOT    = 0x200;  // cfg->vt[0x200]() returns the config-slot owner
    constexpr uintptr_t PD_CONFIG_MAX_ENC    = 0x14;   // owner+0x14: encrypted float, the config charge max
    constexpr uintptr_t PD_SEG_ZERO          = 0x1900; // encrypted int zeroed after the pair copies

    // Per-segment config max (src) -> per-segment current charge (dst), both
    // encrypted ints inside pD, copied by the activation refill.
    struct IntPair { uintptr_t src; uintptr_t dst; };
    constexpr IntPair PD_INT_PAIRS[] = {
        {0x15d4, 0x18a0}, {0x158c, 0x18ac}, {0x164c, 0x18b8}, {0x161c, 0x18c4},
        {0x1718, 0x18d0}, {0x170c, 0x18dc}, {0x1724, 0x18e8}, {0x1700, 0x18f4},
    };

    // ---- Encrypted-value accessors ----
    // Two independent XOR/3-slot systems. Writing these fields directly trips the
    // game's tamper handler, so always go through the getter/setter pair.
    //
    // The image stamps out near-identical accessor families, one per salt
    // function, so prologue matching cannot pick the right copy: all four were
    // located inside the activation refill (sub_1446c52d0) that uses them.
    constexpr uintptr_t SET_ENC_FLOAT_RVA   = 0x2c2530; // (enc, value bits*) -> 3 XOR slots
    constexpr uintptr_t GET_ENC_FLOAT_RVA   = 0x2cd5d0; // float(enc) via XMM0
    constexpr uintptr_t GET_ENC_INT_RVA     = 0x25a9e0; // int32(enc) via EAX
    constexpr uintptr_t SET_ENC_INT_RVA     = 0x258eb0; // (enc, int32*) -> 3 XOR slots
    // (seg_owner, int32_t* out) -> out, float bits in *out: the max total nitro
    // for the car, read from the last 0x88-stride entry of the segment-owner's
    // vector. Called by the HUD sum in Race::Update.
    constexpr uintptr_t NITRO_MAX_TOTAL_RVA = 0x44d2720;

    // Not called by the DLL, recorded because it is the source of truth for the
    // RS_* layout and the fastest way to re-derive it after a patch.
    // Located via its field-name strings; tools/decode_racer_state.py decodes it.
    //
    // Its caller is the "raw_observations" recorder (sub_144639a60): the state it
    // is handed is a COPY in a recording vector, not the live object. The hook
    // stays as a diagnostic, but resolve() must not write through its pointer.
    constexpr uintptr_t RACER_STATE_SERIALISER_RVA = 0x463a1d0;

    // ---- Tokens (premium currency) ----
    // Pointer chain: *(base + APP_MGR_RVA) → AppManager
    //   *(AppManager + PROFILE_MGR_OFF)      → ProfileManager
    //   *(ProfileManager + PROFILE_OBJ_OFF)  → ProfileStruct
    //   *(ProfileStruct + TOKENS_FIELD_OFF)  = int32_t token count
    // UNRESOLVED: this is a .data address, not code, so
    // the prologue-matching trick does not apply - it has to be re-derived from
    // the instruction that references it. Tokens stand down until then.
    constexpr uintptr_t TOKENS_APP_MGR_RVA      = 0;
    constexpr uintptr_t TOKENS_PROFILE_MGR_OFF  = 0x178;     // AppManager → ProfileManager*
    constexpr uintptr_t TOKENS_PROFILE_OBJ_OFF  = 0xe38;     // ProfileManager → ProfileStruct*
    constexpr uintptr_t TOKENS_FIELD_OFF         = 0x18;     // int32_t token count in ProfileStruct

    // ---- Garage level ----
    // uint16_t*(profile, uint16_t* out): reads the word at profile+0x298. The profile
    // parser (sub_143ce60d0) stores "garageLevel" at stats+0x8, and stats is profile+0x290.
    constexpr uintptr_t GET_GARAGE_LEVEL_RVA = 0x37ddc90;

    // ---- Per-racer local-player detection ----
    // pA+0x20: value 3 = local player, 1 = AI
    constexpr uintptr_t PA_PLAYER_IDX       = 0x20;
    constexpr uint32_t  PA_PLAYER_IDX_LOCAL = 3;

} // namespace offsets
