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
    // Current build: Asphalt 9 Steam x64, linked 2026-10-15 15:05:22 UTC
    // (Steam delivered it 2026-11-20; the image grew ~4.5 MB and the nitro
    // charge container was restructured).
    constexpr uint32_t EXPECTED_SIZE_OF_IMAGE = 0x07cd3000;
    constexpr uint32_t EXPECTED_TIMESTAMP     = 0x6ad0ebb2;

    // AOB signatures, IDA style, used in preference to the RVA when non-empty so
    // the tool survives a game patch. Both of these are unique in .text at only
    // 16 bytes, so there is plenty of margin at the lengths used here.
    constexpr const char* RACE_UPDATE_PATTERN =
        "4C 8B DC 53 56 57 41 57 48 83 EC 78 49 89 6B D8 4C 8B FA 48 8B E9 4D 89 63 D0";
    constexpr const char* RACE_SETUP_PATTERN  = "";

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
    constexpr uintptr_t RACE_SETUP_RVA    = 0;

    // Per-frame Race::Update — iterates all racers, fires regardless of recording
    // state. Prototype verified on the 2026-07-23 build: int64_t(void* race,
    // int64_t* deltaTicks); arg2 is an INTEGER tick delta, not a float:
    //     mov rax, qword [rdx] / add qword [rbx+0x2c8], rax
    // The tick unit is not identified; features::speedhack logs the first value seen.
    // 2026-11-20 build: resolved by RACE_UPDATE_PATTERN matching exactly once in
    // .text; the delta load ([rdx]) and the [rbx+0x2c8] accumulation are present.
    // The racer VECTOR moved +8: it now lives at race+0x150..0x158.
    constexpr uintptr_t RACE_UPDATE_RVA = 0x3a84b80;

    // ---- Race object ----
    constexpr uintptr_t RACE_SCRIPTING_ACTOR   = 0x118; // *(race + 0x118) = scripting actor (2026-07-23 value, unused)
    // 2026-11-20 build: the vector moved +8 — verified inside the new Race::Update
    // walk (mov rsi,[rbp+0x150]; mov r12,[rbp+0x158]; cmp rsi,r12).
    constexpr uintptr_t RACE_RACER_VEC_BEGIN   = 0x150; // *(race + 0x150) = Racer** begin
    constexpr uintptr_t RACE_RACER_VEC_END     = 0x158; // *(race + 0x158) = Racer** end
    // Confirmed in the new walk: the HUD nitro sum reads *(race + 0x98) and calls
    // its vt[0x13] to get the segment owner, the same hop nitro_segments_refill uses.
    constexpr uintptr_t RACE_SEG_SOURCE        = 0x98;

    // ---- Racer vector (offsets from scripting actor pointer value) ----
    constexpr ptrdiff_t RACER_VEC_START  = -0x3c0; // *(race_actor + RACER_VEC_START) = void** begin
    constexpr ptrdiff_t RACER_VEC_END    = -0x3b8; // *(race_actor + RACER_VEC_END)   = void** end

    // ---- Per-Racer object: sub-object pointers ----
    // 2026-11-20 build, decoded from the new Race::Update walk (sub_143a84b80):
    // the vector holds wrapper objects; the polymorphic racer (tick accumulator at
    // +0x2c8, vt[0x48]/vt[0x58]/vt[0x78] calls) is *(elem + 0x08). Live slots:
    // +0x10 updated each frame via its vt[2], +0x18 = pB (vt[3] called with the
    // frame delta), +0x28 = pD (sub_143a6cd80(pD,&delta) each frame — the charge
    // update, so the pD role is confirmed, not just "still loaded"),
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
    // pB itself (elem + 0x18) is confirmed live on the 2026-11-20 build: the new
    // walk calls pB->vt[3] with the frame delta every Race::Update. These FIELD
    // offsets are 2026-07-23 values and were not re-derived: the 2026-11-20
    // discharge cycle lives entirely in pD (sub_143a6cd80 depletes the +0x50
    // counter, sub_143a6fcc0 refills on activation), so nitro_hold_full writes
    // none of them. PB_NITRO_ACTIVE is read for the snapshot display only.
    constexpr uintptr_t PB_NITRO_ACTIVE     = 0x72; // byte: 1 = nitro currently firing (display-only read)
    constexpr uintptr_t PB_DISCHARGE_TIMER  = 0xc0; // 2026-07-23 values, unused by the 2026-11-20 nitro hold
    constexpr uintptr_t PB_DISCHARGE_GATE   = 0xc8;
    constexpr uintptr_t PB_RECHARGE_TIMER   = 0xa0;
    constexpr uintptr_t PB_RECHARGE_GATE    = 0xa8;

    // int64_t(void* pB, int32_t state, float @ xmm1): 1=on, 0=off, 3=depleted;
    // third arg unidentified. Not called by the DLL. The 2026-07-23 RVA does not
    // carry over to the 2026-11-20 build.
    constexpr uintptr_t NITRO_ACTIVATE_RVA  = 0;

    // ---- pD (nitro charge container) field offsets ----
    // 2026-11-20 build, decoded from the charge-update path itself:
    //   sub_143a6cd80 (pD, &delta) — the per-frame charge update: bails when
    //       +0x180c is zero, ticks the +0x10/+0x58 timers, gains charge, and
    //       depletes the +0x50 counter through its vt[5] (depleted event when
    //       the counter passes 5,000,000);
    //   sub_143a6fcc0 (pD) — the on-activation refill: resets the +0x20 and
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
    // 2026-11-20 build, pinned by structure + role. The image stamps out
    // near-identical accessor families, one per salt function, so prologue
    // matching cannot pick the right copy; each pair below was located inside
    // the code that uses it, then verified on the family shape (getter decodes
    // 3 cells and fires the tamper handler when they diverge; setter writes the
    // same three cells the getter reads).
    //
    // float pair: salt fn sub_1402fade0, cells data_14777bf10/bf24. Get:
    //   sub_14030d730 (returns via movd xmm0); Set: sub_1402fa900. Used by the
    //   pD charge update (sub_143a6cd80: Get at cfgowner+0x14, Set at pD+0x1810).
    // int pair: salt fn sub_140286c80, cells data_14777ba5c/ba68. Get:
    //   sub_1402861f0 (returns via eax); Set: sub_140287bd0. Found inside the
    //   on-activation refill (sub_143a6fcc0) copying PD_INT_PAIRS.
    constexpr uintptr_t SET_ENC_FLOAT_RVA   = 0x2fa900; // (enc, value bits*) -> 3 XOR slots
    constexpr uintptr_t GET_ENC_FLOAT_RVA   = 0x30d730; // float(enc) via XMM0
    constexpr uintptr_t GET_ENC_INT_RVA     = 0x2861f0; // int32(enc) via EAX
    constexpr uintptr_t SET_ENC_INT_RVA     = 0x287bd0; // (enc, int32*) -> 3 XOR slots
    // (seg_owner, int32_t* out) -> out, float bits in *out: the max total nitro
    // for the car, read from the last 0x88-stride entry of the segment-owner's
    // vector. The HUD sum in Race::Update (sub_1437a16d0) uses it exactly like
    // the 2026-07-23 sub_144666cb0 did, on the same seg_owner object.
    constexpr uintptr_t NITRO_MAX_TOTAL_RVA = 0x37a16d0;

    // Not called by the DLL, recorded because it is the source of truth for the
    // RS_* layout and the fastest way to re-derive it after a patch.
    // 2026-11-20 build: located via its field-name strings; all 33 decoded pairs
    // match the 2026-07-23 layout exactly, so every RS_* below still holds. The
    // field lea changed shape: `48 8D 46 <imm8>` (lea rax,[rsi+off]) instead of
    // `49 8D 4x <imm8>` — tools/decode_racer_state.py accepts both.
    //
    // Its caller chain turned out to be the "raw_observations" recorder
    // (sub_1439877c0: strings "abs_time_s" / "car_state" / "raw_observations"):
    // the state it is handed is a COPY embedded at entry+0x110 of a 0x2d0-stride
    // recording vector, not the live object. The hook stays as a diagnostic (it
    // dumps a field-verified state), but resolve() must not use its pointer as
    // a write target.
    constexpr uintptr_t RACER_STATE_SERIALISER_RVA = 0x3987ed0;

    // ---- Tokens (premium currency) ----
    // Pointer chain: *(base + APP_MGR_RVA) → AppManager
    //   *(AppManager + PROFILE_MGR_OFF)      → ProfileManager
    //   *(ProfileManager + PROFILE_OBJ_OFF)  → ProfileStruct
    //   *(ProfileStruct + TOKENS_FIELD_OFF)  = int32_t token count
    // UNRESOLVED on the 2026-07-23 build: this is a .data address, not code, so
    // the prologue-matching trick does not apply - it has to be re-derived from
    // the instruction that references it. Tokens stand down until then.
    constexpr uintptr_t TOKENS_APP_MGR_RVA      = 0;
    constexpr uintptr_t TOKENS_PROFILE_MGR_OFF  = 0x178;     // AppManager → ProfileManager*
    constexpr uintptr_t TOKENS_PROFILE_OBJ_OFF  = 0xe38;     // ProfileManager → ProfileStruct*
    constexpr uintptr_t TOKENS_FIELD_OFF         = 0x18;     // int32_t token count in ProfileStruct

    // ---- Per-racer local-player detection ----
    // pA+0x20: value 3 = local player, 1 = AI
    constexpr uintptr_t PA_PLAYER_IDX       = 0x20;
    constexpr uint32_t  PA_PLAYER_IDX_LOCAL = 3;

} // namespace offsets
