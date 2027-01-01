#pragma once
#include <cstddef>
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
    constexpr uintptr_t RACE_SETUP_INTERFACE = 0x4c0; // into the race: what Race::Setup gets

    // Per-frame Race::Update — iterates all racers, fires regardless of recording
    // state. int64_t(void* race, int64_t* deltaTicks): arg2 is an INTEGER tick
    // delta, not a float, accumulated into the racer entity's +0x2c8.
    // Microseconds, already derived from the race step's delta (see RACE_STEP_RVA).
    constexpr uintptr_t RACE_UPDATE_RVA = 0x46de0f0;

    // ---- Race object ----
    constexpr uintptr_t RACE_SCRIPTING_ACTOR   = 0x118; // *(race + 0x118) = scripting actor (2026-07-23 value, unused)
    // Read from the Race::Update loop bounds.
    constexpr uintptr_t RACE_RACER_VEC_BEGIN   = 0x178; // *(race + 0x178) = Racer** begin
    constexpr uintptr_t RACE_RACER_VEC_END     = 0x180; // *(race + 0x180) = Racer** end

    // ---- Racer vector (offsets from scripting actor pointer value) ----
    constexpr ptrdiff_t RACER_VEC_START  = -0x3c0; // *(race_actor + RACER_VEC_START) = void** begin
    constexpr ptrdiff_t RACER_VEC_END    = -0x3b8; // *(race_actor + RACER_VEC_END)   = void** end

    // ---- Per-Racer object: sub-object pointers ----
    // Decoded from the Race::Update walk (sub_1446de0f0):
    // the vector holds wrapper objects; the polymorphic racer (tick accumulator at
    // +0x2c8, vt[0x48]/vt[0x58]/vt[0x78] calls) is *(elem + 0x08). Live slots:
    // +0x10 updated each frame via its vt[2], +0x18 = pB (vt[3] called with the
    // frame delta), +0x28 = the violation detector (sub_1446c5140 records a code),
    // +0x20 the player, queried for its interfaces by id (see DRIVE_CONTROLLER_ID),
    // +0x38 updated via its vt[0xe], +0x40 holds a config chain, +0x50 the car
    // interface. PA is pinned back at +0x10: the slot is confirmed live, see PA_MARK.
    constexpr uintptr_t RACER_ENTITY     = 0x08;   // *(elem + 0x08) = racer object (accumulator +0x2c8)
    constexpr uintptr_t RACER_PA         = 0x10;   // *(elem + 0x10) = participant-info object (see PA_MARK)
    constexpr uintptr_t RACER_PB         = 0x18;   // *(elem + 0x18) = respawn/stuck manager
    constexpr uintptr_t RACER_PLAYER     = 0x20;   // *(elem + 0x20) = player, vt[0] is queryInterface(id*)
    constexpr uintptr_t RACER_PD         = 0x28;   // *(elem + 0x28) = per-car violation detector, never written
    // The player's DRIVE_CONTROLLER_ID interface, null without one. Stored by the racer's
    // constructor (sub_1446cf810).
    constexpr uintptr_t RACER_DRIVE_CONTROLLER = 0x30;
    constexpr uintptr_t RACER_P38        = 0x38;   // *(elem + 0x38) = updated each frame via its vt[0xe]
    constexpr uintptr_t RACER_P40        = 0x40;   // *(elem + 0x40) = config-chain holder
    constexpr uintptr_t RACER_CAR        = 0x50;   // *(elem + 0x50) = car interface (see CAR_VT_*)

    // One record of the detector: uint8_t type, int32_t source at +4, int64_t time at +8.
    constexpr uintptr_t EVIDENCE_STRIDE    = 0x10;
    // int64_t(detector, uint8_t type): the records' only writer, never called through so a
    // race records nothing and its request's "evidences" stay empty.
    constexpr uintptr_t EVIDENCE_RECORD_RVA = 0x46c5140;
    // The one serialiser every race-end request writes its anticheat section through,
    // whatever the race; its "evidences" pair argument is what the hook swaps for an empty one.
    constexpr uintptr_t EVIDENCE_SERIALISE_RVA = 0x3f5ac00;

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
    constexpr uintptr_t RS_POSITION         = 0x28; // float[3] world position  x,y,z (z is up)
    constexpr uintptr_t RS_ROTATION         = 0x34; // float[4] quaternion      w,x,y,z
    constexpr uintptr_t RS_INPUT_THROTTLE   = 0x44; // float inputThrottle
    constexpr uintptr_t RS_INPUT_STEERING   = 0x48; // float inputSteering
    constexpr uintptr_t RS_VELOCITY         = 0x64; // float[3] optLinearVelocity  x,y,z
    constexpr uintptr_t RS_ANG_VELOCITY     = 0x74; // float[3] optAngularVelocity x,y,z

    // ---- Car interface ----
    // *(racer + RACER_CAR). Slots were named through the script bindings: the handler
    // of "::scripting::Racer::GainNitroPoints" ends in vt[0x208], GetMaxNitroPoints in
    // vt[0x1f8], IsWrecked in vt[0x178]. Position and nitro also match the recorder
    // sub_14472a95c, which divides the points by the maximum.
    constexpr uintptr_t CAR_VTABLE_RVA      = 0x65d9928;
    constexpr uintptr_t CAR_VT_POSITION     = 0x88;  // Vec3*(car, Vec3* out)
    constexpr uintptr_t CAR_VT_VELOCITY     = 0x118; // Vec3*(car, Vec3* out)
    constexpr uintptr_t CAR_VT_ANG_VELOCITY = 0x120; // Vec3*(car, Vec3* out)
    // Bytes in the order of the RacerState bools: jumping, landing, drifting, barrel rolling,
    // spinning, reversing, on the ground. Read relative to the car's complete object.
    constexpr uintptr_t CAR_MOTION_BACK     = 0x718;
    constexpr uintptr_t CAR_VT_JUMPING      = 0x168; // bool(car): the first of those bytes
    constexpr uintptr_t CAR_VT_WRECKED      = 0x178; // bool(car)
    constexpr uintptr_t CAR_VT_NITRO_MAX    = 0x1f8; // ProtectedFloat*(car)
    constexpr uintptr_t CAR_VT_NITRO_STATE  = 0x200; // NitroState*(car)
    constexpr uintptr_t CAR_VT_NITRO_GAIN   = 0x208; // void(car, ProtectedFloat*, int source, float)
    constexpr uintptr_t NITRO_STATE_FIRING  = 0x01;  // bool: the level in the byte before is active
    constexpr uintptr_t NITRO_STATE_POINTS  = 0x14;  // ProtectedFloat
    // Read by the nitro button's handler (sub_1447a7f80).
    constexpr uintptr_t NITRO_STATE_ALLOWED = 0x41;  // bool
    constexpr uintptr_t NITRO_STATE_LEVELS  = 0x42;  // bool[3]: the race allows level 1, 2 and 3

    constexpr uintptr_t PROTECTED_FLOAT_DECODE_RVA = 0x2cd5d0; // float(const ProtectedFloat*)
    constexpr uintptr_t PROTECTED_FLOAT_ENCODE_RVA = 0x2c2530; // void(ProtectedFloat*, const float*)

    // ---- Car physics ----
    // holder = car - *(int32_t*)(car - 4) - CAR_PHYSICS_BASE_BACK - CAR_PHYSICS_BACK, and
    // view = *holder. The physics interface sits at view + 8 + vbtable[PHYSICS_VBTABLE_ENTRY],
    // or a wrapper that forwards to the next view. The view at 0x2018 is another one: it
    // only publishes a copy of the position and velocity, through entry 0x08.
    constexpr uintptr_t CAR_PHYSICS_BASE_BACK = 0x108; // only in classes that wrap CAR_VTABLE_RVA's
    constexpr uintptr_t CAR_PHYSICS_BACK      = 0x2008;
    constexpr uintptr_t PHYSICS_VBTABLE_ENTRY = 0x0c;
    // How far before an interface with this vtable the object behind it is. The distances are
    // what the vtable's own thunks subtract, besides the int32_t at interface - 4.
    struct PhysicsInterface {
        uintptr_t vtable_rva;
        uintptr_t back;
    };
    constexpr PhysicsInterface PHYSICS_INTERFACES[] = { // to the physics object
        { 0x65db000, 0x3690 }, { 0x65e04a8, 0x36f0 }, { 0x65e16b8, 0x3938 }, { 0x65e87c0, 0x36a0 }
    };
    constexpr PhysicsInterface PHYSICS_WRAPPERS[] = {   // to the view it forwards to
        { 0x65db948, 0x78 }, { 0x65e0bf0, 0x80 }        // the second one is multiplayer's
    };
    constexpr uintptr_t PHYSICS_IMPACT        = 0x15b8; // collected impacts, vt[0x10] clears them
    constexpr uintptr_t IMPACT_VT_RESET       = 0x10;
    // The rigid body the physics step (sub_1447c88a0) moves.
    constexpr uintptr_t PHYSICS_BODY          = 0x18;
    constexpr uintptr_t BODY_VT_SET_VELOCITY  = 0x90; // void(body, const Vec3*), in m/s
    constexpr uintptr_t BODY_VT_GET_VELOCITY  = 0xa0; // Vec3*(body, Vec3* out)
    constexpr uintptr_t PHYSICS_THROTTLE      = 0x1d0; // float, below 0 for reverse
    constexpr uintptr_t PHYSICS_WRECK_STATE   = 0x12bc; // int: 0 when not wrecked
    // SpeedLimit*(physics, SpeedLimit* out): each step scales the body's velocity down to it.
    constexpr uintptr_t PHYSICS_SPEED_LIMIT_RVA  = 0x47c2d70;
    // void(physics, const float* seconds): moves the speed towards a target, once per step.
    constexpr uintptr_t PHYSICS_SPEED_ASSIST_RVA = 0x47bb830;

    // int64_t(physics, int state, bool): the only writer of the wreck state at physics+0x12bc.
    constexpr uintptr_t SET_WRECK_STATE_RVA = 0x47d9440;

    // ---- Respawn manager ----
    // *(racer + RACER_PB). Its update adds up the time since a wreck and respawns the car after
    // 2 s. It also handles cars that are stuck, off the track or going the wrong way.
    constexpr uintptr_t RESPAWN_UPDATE_RVA   = 0x470b410;
    constexpr uintptr_t RESPAWN_VT_UPDATE    = 0x18; // void(manager, const int64_t* delta_us)
    constexpr uintptr_t RESPAWN_VT_RESPAWN   = 0x28; // void(manager, int reason)
    constexpr int32_t   RESPAWN_REASON_WRECK = 1;
    constexpr uintptr_t RESPAWN_MODE         = 0x20; // int: only 0 respawns after a wreck
    constexpr uintptr_t RESPAWN_ALLOWED      = 0x74; // bool: false when someone else decides

    // ---- Drive mode ----
    // Interface of the local player that "::scripting::Tutorial::EnableAutopilot" ends in
    // (sub_140972280). The controller applies the mode again every tick (sub_14063bd30).
    constexpr uint64_t  DRIVE_CONTROLLER_ID  = 0x6a9416e2ec8d3561;
    constexpr uintptr_t DRIVE_VT_SET_MODE    = 0x00; // void(controller, int mode)
    constexpr uintptr_t DRIVE_VT_GET_MODE    = 0x08; // int(controller)
    constexpr uintptr_t DRIVE_SET_MODE_RVA   = 0x63a13c;
    constexpr uintptr_t DRIVE_GET_MODE_RVA   = 0x639b4c;
    // 0 is manual. 1, the tutorial's, forbids the AI nitro and drifts; 2 allows both, and is
    // what the game sets itself once you cross the finish line.
    constexpr int32_t   DRIVE_MODE_AUTOPILOT = 2;
    // The object sub_14063bd30 works on starts this far before the controller's complete object.
    constexpr uintptr_t DRIVE_CONTROLLER_BACK = 0x178;
    constexpr uintptr_t DRIVERS_OUTPUT        = 0x18; // takes the steering of the driver in charge
    constexpr uintptr_t DRIVERS_AI            = 0x60; // switched on by the auto-pilot modes
    constexpr uintptr_t DRIVERS_MANUAL        = 0x68;
    constexpr uintptr_t DRIVER_OUTPUT_VTABLE_RVA = 0x65d9d08;
    // void(output): the AI's own trigger (sub_1448cae90), taken for its 360. The car only reads
    // it in the auto-pilot modes.
    constexpr uintptr_t DRIVER_OUTPUT_VT_SPIN = 0xa0;

    // void(driver, {uint8_t level, bool present}*): called every step with the nitro level the
    // AI wants, 0 plain to 3 shockwave. Starts it, or stops what is burning when it wants less.
    constexpr uintptr_t AI_APPLY_NITRO_RVA          = 0x487e020;
    // Steering*(driver, Steering* out, ...): vtable slot 0x38 of every AI driver class.
    constexpr uintptr_t AI_STEER_RVA                = 0x4881af0;
    constexpr uintptr_t AI_STEERING_DRIFT           = 0x00; // bool, from the path it picked
    constexpr uintptr_t AI_STEERING_VALUE           = 0x04; // float, -1 to 1
    constexpr uintptr_t AI_DRIVER_TARGET            = 0xa8; // float[3]: the road point it steers at
    constexpr uintptr_t AI_DRIVER_DIRECTION         = 0xb4; // float[3]: where the road goes there
    // int64_t(driver, float* steer, float* drift): steers at AI_DRIVER_TARGET. AI_STEER_RVA's own
    // fallback at low speed. The steering still has to be limited to -1..1.
    constexpr uintptr_t AI_STEER_TO_POINT_RVA       = 0x4882010;
    // int64_t*(driver, int64_t* out, track, road): the road to take at the end of another one.
    // Switching an AI driver on (sub_144885650) hands this to its route.
    constexpr uintptr_t AI_CHOOSE_ROAD_RVA          = 0x48852d0;
    constexpr uintptr_t AI_DRIVER_ROUTE             = 0xa0;
    constexpr uintptr_t ROUTE_CURRENT_ROAD          = 0x200; // int64_t id
    constexpr uintptr_t TRACK_VT_ROAD               = 0x98; // road*(track, int64_t* id)
    constexpr uintptr_t ROAD_ID                     = 0x00;
    constexpr uintptr_t ROAD_POINTS                 = 0x10; // begin, end
    constexpr uintptr_t ROAD_POINT_STRIDE           = 0x88;
    constexpr uintptr_t ROAD_POINT_POSITION         = 0x08; // float[3], z is up
    constexpr uintptr_t ROAD_SUCCESSORS             = 0xe8; // begin, end of int64_t ids
    // car interface = view + 8 + vbtable entry, with view = *(driver + AI_DRIVER_CAR).
    constexpr uintptr_t AI_DRIVER_CAR               = 0x18;
    constexpr uintptr_t AI_DRIVER_CAR_VBTABLE_ENTRY = 0x1c;

    // ---- Collectibles ----
    // collectible*(self, ..., int complete): the race's own class, with the player's effects.
    constexpr uintptr_t CREATE_COLLECTIBLE_RVA  = 0x509b30;
    // void*(self, uint8_t flags): its deleting destructor, vtable slot 0x10.
    constexpr uintptr_t DESTROY_COLLECTIBLE_RVA = 0x509eb0;
    constexpr uintptr_t COLLECTIBLE_POSITION    = 0x18;  // float[3], in the world
    constexpr uintptr_t COLLECTIBLE_LOGIC       = 0x148;
    constexpr uintptr_t COLLECTIBLE_EFFECT      = 0x158;
    // What this race put there (sub_14050a1c0). Its first method returns the type, too.
    constexpr uintptr_t COLLECTIBLE_EFFECT_DEFINITION      = 0x20;
    constexpr uintptr_t COLLECTIBLE_LOGIC_IFACE            = 0x50;
    constexpr uintptr_t COLLECTIBLE_LOGIC_IFACE_VTABLE_RVA = 0x65dc498; // uint8_t type() first
    constexpr uintptr_t COLLECTIBLE_LOGIC_PICKED_UP        = 0xf8;      // bool
    constexpr uintptr_t COLLECTIBLE_LOGIC_AVAILABLE        = 0xfb;      // bool, from sub_1447e47e0
    // The types events swap for their own items. Available within 300 m of a car.
    constexpr uint8_t   COLLECTIBLE_FIRST_PLACEHOLDER      = 0xc;
    constexpr uint8_t   COLLECTIBLE_LAST_PLACEHOLDER       = 0xe;

    // int64_t(mode, int64_t* delta_us): one race frame. Hands the delta to the physics
    // step (sub_1446bc850), the race logic and the timers. Safe to call again right away: its
    // caller (sub_14054d390) splits long frames into steps of at most 100 ms the same way.
    constexpr uintptr_t RACE_STEP_RVA = 0x5682d0;

    // ---- Race phases ----
    constexpr uintptr_t RACE_PHASE               = 0x3c0; // int: 1 intro, 2 countdown, 3 racing
    // void(race): vtable slot 0x10 of every race class, goes from the intro to the countdown.
    constexpr uintptr_t RACE_START_COUNTDOWN_RVA = 0x46dbb40;
    // uint32_t*(): the game's own switch. The timed and the scene countdown end at once if it is
    // on when they start. Three int copies, each XORed with its address and a key of its own.
    constexpr uintptr_t COUNTDOWN_SKIP_FLAG_RVA  = 0x4738890;
    // bool(const uint32_t* flag): decodes such a flag, and reports copies that disagree.
    constexpr uintptr_t READ_PROTECTED_BOOL_RVA  = 0x2754a0;

    // ---- Race goals ----
    // A goal is a vector of 0x20-byte conditions (jtl::variant, type at +0x18). The race
    // stat each one compares comes from sub_1437e0f40.
    // bool(result, goal*): all conditions met. Only called when the race ends, by the
    // loop that records completed goals on the profile (sub_140741b20).
    constexpr uintptr_t GOAL_MET_RVA = 0x37e0c10;
    // vector<int>*(out, race, racer, stats, conditions*, int): one state per condition for
    // the in-race display; 0 undecided, 1 completed, 2 failed.
    constexpr uintptr_t GOAL_LIVE_STATES_RVA = 0x17c9a00;

    // Career races use neither of those: they send their stats, and the flag shows what the
    // profile says afterwards.
    // int64_t(service, const int* eventId, const int* carId, int, callback). Holds the
    // string CareerStartRace.
    constexpr uintptr_t CAREER_START_RACE_RVA = 0x1ec1520;
    // int64_t(service, const int* attemptId, RaceStats*, opponents, token, callback). The id
    // is new for every attempt and says nothing about the event.
    constexpr uintptr_t CAREER_FINISH_RACE_RVA = 0x1ec1150;
    // int64_t(service, const int* attemptId, const void* reason, callback). Holds the string
    // CareerCancelRace.
    constexpr uintptr_t CAREER_CANCEL_RACE_RVA = 0x1ec0e30;

    // ---- Free restart ----
    // void*(command, response): hands the answer to CareerStartRace to the request's callback.
    // It empties the response on the way.
    constexpr uintptr_t CAREER_START_ANSWERED_RVA = 0x1d1e3e0;
    // The same for TLEventStartRace.
    constexpr uintptr_t EVENT_START_ANSWERED_RVA  = 0x1dde6b0;
    // The answer is an optional at the front of both the response and the callback's result, so
    // the byte right behind it tells whether the start was accepted. The daily event's has the
    // career's fields first; what follows them owns no memory.
    constexpr uintptr_t START_ANSWER_VTABLE_RVA   = 0x6286020;
    constexpr uintptr_t START_ANSWER_RECORDS      = 0x08;  // vector of {string, vector<int>}
    constexpr uintptr_t START_ANSWER_NUMBERS      = 0x20;  // vector<int>
    constexpr uintptr_t START_ANSWER_ATTEMPT_ID   = 0x38;  // int32, -1 once moved from
    constexpr size_t    CAREER_START_ANSWER_SIZE  = 0x40;
    constexpr size_t    EVENT_START_ANSWER_SIZE   = 0x50;
    // The result ends in the error, an optional whose flag is the byte at 0x490 or 0x4a0.
    constexpr size_t    CAREER_START_RESULT_SIZE  = 0x498;
    constexpr size_t    EVENT_START_RESULT_SIZE   = 0x4a8;
    // void*(answer*, const answer*): deep copies the records; the rest is left alone.
    constexpr uintptr_t COPY_ANSWER_RECORDS_RVA   = 0xeb9e90;
    // vector<int>*(out, const vector<int>*)
    constexpr uintptr_t COPY_INT_LIST_RVA         = 0x608bb0;
    constexpr uintptr_t FREE_ANSWER_RECORDS_RVA   = 0x678490;
    constexpr uintptr_t FREE_INT_LIST_RVA         = 0x26a890;
    // Restarting and quitting a career race cancel the attempt with a callback that wraps a plain
    // function, one that does nothing.
    constexpr uintptr_t FUNCTION_CALLABLE_VTABLE_RVA = 0x6400380;
    constexpr uintptr_t FUNCTION_CALLABLE_TARGET     = 0x08;
    constexpr uintptr_t NO_OP_FUNCTION_RVA           = 0x2562f0;
    // The daily event's cancel callback. It only frees the result it is given (sub_141c8a9b0).
    constexpr uintptr_t EVENT_CANCEL_CALLABLE_VTABLE_RVA = 0x641fb30;
    // int64_t(pause screen): opens the restart popup and returns once it is answered. The byte
    // is set while the popup is open, and stays set only when the restart was confirmed.
    constexpr uintptr_t PAUSE_ASK_RESTART_RVA     = 0x2457bf0;
    constexpr uintptr_t PAUSE_RESTART_CONFIRMED   = 0x4d3;
    constexpr uintptr_t PAUSE_VT_ASK_RESTART      = 0x230;
    // What PAUSE_ASK_RESTART_RVA calls once the popup is confirmed: void(pause screen) twice, of
    // which the second cancels the attempt, then void(screen, const int32_t* result, bool).
    constexpr uintptr_t PAUSE_RESTART_REPORT_RVA  = 0x2457ea0;
    constexpr uintptr_t PAUSE_RESTART_CANCEL_RVA  = 0x2456a10;
    constexpr uintptr_t CLOSE_SCREEN_RVA          = 0xd7f600;
    constexpr int32_t   PAUSE_RESULT_RESTART      = 3;
    // void(pause screen): greys RESTART out when the car has no fuel, and in a daily event also
    // when there are fewer tickets than a race costs. It makes the two calls below on the button.
    constexpr uintptr_t PAUSE_UPDATE_BUTTONS_RVA       = 0xbbca20;
    constexpr uintptr_t EVENT_PAUSE_UPDATE_BUTTONS_RVA = 0x276ba50;
    constexpr uintptr_t PAUSE_RESTART_BUTTON      = 0x400;
    constexpr uintptr_t BUTTON_BASES_ACTIVE       = 0x10;  // int32_t, from BUTTON_BASES
    constexpr uintptr_t BUTTON_ACTIVE_VT_SET      = 0x08;  // void(bool)
    constexpr uintptr_t BUTTON_BASES_LOOK         = 0x0c;  // int32_t, from BUTTON_BASES
    constexpr uintptr_t BUTTON_LOOK_VT_SET        = 0x28;  // void(bool)
    // int32_t*(event, out): what DAILY_EVENT_VT_COST ends up in. The return address is the one
    // of "Not enough TLE Tickets to start TLE race", which runs before the start request.
    constexpr uintptr_t DAILY_EVENT_COST_RVA      = 0x176abe0;
    constexpr uintptr_t TICKET_CHECK_RETURN_RVA   = 0x7a44be;
    // void(race HUD): opens the pause menu if the race allows it. Does not wait for it to close.
    constexpr uintptr_t HUD_PAUSE_RVA             = 0x21bc610;
    constexpr uintptr_t HUD_VT_PAUSE              = 0x240;

    // ---- Names above cars ("flying HUD") ----
    // void(hud), every frame: shows the tag of a car that is up to 3 places ahead and within 60 m.
    constexpr uintptr_t UPDATE_TAGS_RVA      = 0x26eb9a0;
    constexpr uintptr_t HUD_RACE             = 0x228;
    constexpr uintptr_t HUD_LOCAL_PLAYER     = 0x238;
    constexpr uintptr_t HUD_TAGS             = 0x378; // vector of tag*, in the order of the cars
    constexpr uintptr_t HUD_TAGS_ALLOWED     = 0x3c1; // bool
    constexpr uintptr_t LOCAL_PLAYER_VT_GET  = 0x18;  // player**(holder, player** out)
    constexpr uintptr_t LOCAL_VIEW_ENTRY     = 0x04;
    constexpr uintptr_t LOCAL_VIEW_VT_CAMERA = 0x50;  // camera**(view, camera** out)
    constexpr uintptr_t HUD_CAMERA_VT_POSITION = 0x18; // const Vec3*(camera)
    constexpr uintptr_t HUD_CAMERA_VT_FORWARD  = 0x38; // Vec3*(camera, Vec3* out)
    // projection*(camera, projection* out, const Vec3* world): x and y from -1 to 1, y up.
    constexpr uintptr_t HUD_CAMERA_VT_PROJECT  = 0x70;
    constexpr uintptr_t HUD_PROJECTION_VALID   = 0x0c; // bool
    // The function a HUD hands to the UI to be called on every frame, and what it is called on.
    constexpr uintptr_t HUD_TICK             = 0x178;
    constexpr uintptr_t HUD_TICK_OBJECT      = 0x188;
    constexpr uintptr_t HUD_TICK_RVA         = 0x26eb240;
    // void*(screen, int64_t* time, int64_t* delta), for every open screen on every frame.
    constexpr uintptr_t SCREEN_UPDATE_RVA    = 0x9d8fe0;
    constexpr uintptr_t SCREEN_HANDLE        = 0x148;
    // bool(handle): false for a screen covered by another. Its UI is then not updated or drawn.
    constexpr uintptr_t SCREEN_SHOWN_RVA     = 0x43fc1e0;
    // Virtual base table of these objects, and the entries used in it.
    constexpr uintptr_t HUD_OBJECT_BASES     = 0x08;
    constexpr uintptr_t RACE_VIEW_ENTRY      = 0x04;
    constexpr uintptr_t PLAYER_CAR_ENTRY     = 0x0c;
    constexpr uintptr_t TAG_VIEW_ENTRY       = 0x08;
    constexpr uintptr_t RACE_VIEW_VT_CARS    = 0x20;  // list*(race)
    constexpr uintptr_t RACE_VIEW_VT_STATE   = 0x90;  // int(race)
    constexpr int32_t   RACE_VIEW_RUNNING    = 3;
    constexpr uintptr_t CAR_LIST_VT_AT       = 0x58;  // car**(list, car** out, size_t index)
    // The game shows no tag unless the first is true and the second false.
    constexpr uintptr_t TAGGED_CAR_VT_SHOWN  = 0x120; // bool(car)
    constexpr uintptr_t TAGGED_CAR_VT_HIDDEN = 0x188; // bool(car)
    constexpr uintptr_t SET_TAG_VISIBLE_RVA  = 0x29768b0; // void(tag view, bool)
    // void(tag widget, const float*): 1 is opaque. The game fades the tag out with the distance.
    constexpr uintptr_t SET_TAG_OPACITY_RVA  = 0x21d0ae0;
    constexpr uintptr_t TAGGED_CAR_VT_POSITION = 0xb8; // Vec3*(car, Vec3* out)
    constexpr uintptr_t TAG_VIEW_VT_SET_VISIBLE = 0x18; // void(tag view, bool)
    constexpr uintptr_t TAG_VIEW_VT_VISIBLE  = 0x20;  // bool(tag view)
    // The HUD itself has the same interface.
    constexpr uintptr_t HUD_VIEW_ENTRY       = TAG_VIEW_ENTRY;
    constexpr uintptr_t TAG_WIDGET           = 0x148;
    // The widgets with a player's name: multiplayer, and its takedown variant.
    constexpr uintptr_t NAME_TAG_VTABLE_RVAS[] = {0x64340f8, 0x6436fa8};
    constexpr uintptr_t NAME_TAG_PLAYER      = 0x228;
    constexpr uintptr_t NAME_TAG_USER_INFO   = 0x258; // see USER_INFO_NAME_LABEL

    // ---- Platform icons ----
    // int64_t(screen**, int platform, icon, int style, bool, bool): shows the exact platform only
    // when it is the player's own, else a generic mobile, PC or console icon. Platforms: 1 and 2
    // Apple, 3 Android, 4 Windows, 5 Xbox, 6 Steam, 7 Epic, 8 PlayStation, 9 Switch.
    constexpr uintptr_t SHOW_PLATFORM_ICON_RVA = 0x21a2200;
    // path*(path* out, int platform, int style): the exact platform's icon.
    constexpr uintptr_t PLATFORM_ICON_PATH_RVA = 0x21a0d70;
    // int64_t(screen**, icon, const path*): changes nothing when the file is missing.
    constexpr uintptr_t LOAD_ICON_RVA          = 0xae2fa0;
    // void*(result*, screen, const path*): loads any layout file, used by LOAD_ICON_RVA.
    constexpr uintptr_t LOAD_LAYOUT_RVA        = 0xae06b0;
    constexpr uintptr_t LAYOUT_RESULT_OK       = 0x08; // bool, false when the file is missing
    constexpr uintptr_t FREE_PATH_RVA          = 0x28a0f0; // void(path + PATH_CONTENTS)
    constexpr uintptr_t PATH_CONTENTS          = 0x08;
    constexpr uintptr_t PATH_SIZE              = 0x30;

    // ---- Multiplayer Series farm ----
    // Layouts observed in the Multiplayer Series run and matched to their constructors.
    constexpr uintptr_t MULTIPLAYER_HUB_VTABLE_RVA = 0x6452cf8;
    constexpr uintptr_t MULTIPLAYER_CAR_LIST_VTABLE_RVA = 0x64fd790;
    constexpr uintptr_t MULTIPLAYER_CAR_LIST_SERIES = 0x8e0;
    constexpr uintptr_t MULTIPLAYER_CAR_SELECTION_VTABLE_RVA = 0x650a430;
    constexpr uintptr_t MULTIPLAYER_RESULTS_VTABLE_RVA = 0x64b76c0;
    constexpr uintptr_t MULTIPLAYER_RESULTS_KEY_RVA = 0x2751b10;
    constexpr uintptr_t MULTIPLAYER_RESULTS_ANIMATION = 0x5e8; // null once it has ended
    constexpr uintptr_t MULTIPLAYER_REPUTATION_VTABLE_RVA = 0x64b6618;
    constexpr uintptr_t MULTIPLAYER_END_SERIES_VTABLE_RVA = 0x64cb3f8;
    constexpr uintptr_t MULTIPLAYER_PROMOTED_VTABLE_RVAS[] = {
        0x64fbdd0, 0x64fc1f8, 0x64fc680, 0x64fcb88
    };
    // Key handlers that press the one button of their screen, and only while it is shown.
    struct KeyedButton {
        uintptr_t key_rva;
        uintptr_t button;
    };
    constexpr KeyedButton MULTIPLAYER_LEAGUE_SCREENS[] = {
        { 0x2a63b00, 0x2d0 }, { 0x2a64a40, 0x2f0 }, { 0x2a66df0, 0x2f8 }, { 0x2a69740, 0x2e0 },
        { 0x2a61820, 0x2d0 }, // demotion
        { 0x282e6f0, 0x2e0 }  // rewards at the end of a series
    };
    // The hub is only a frame. Its "hub_container" holds the panel of the series.
    constexpr uintptr_t MULTIPLAYER_HUB_CONTAINER = 0x310;
    // Containers and their children keep a table of int32_t offsets at + 8, counted from there.
    constexpr uintptr_t WIDGET_BASES              = 0x08;
    constexpr uintptr_t WIDGET_BASES_CAST         = 0x04;
    constexpr uintptr_t WIDGET_BASES_CONTAINER    = 0x0c;
    constexpr uintptr_t WIDGET_VT_CAST            = 0x00; // void*(widget, const uint64_t* type id)
    constexpr uint64_t  WIDGET_TYPE_ID            = 0x87380bf362ba5c53;
    constexpr uint64_t  PLACED_WIDGET_TYPE_ID     = 0x2cd6059dca031f02;
    constexpr uint64_t  CONTAINER_TYPE_ID         = 0xf06d5354d3e9446d;
    constexpr uint64_t  LABEL_TYPE_ID             = 0xd14dafbbb97c4019;
    constexpr uint64_t  TEXT_STYLE_TYPE_ID        = 0x7ddb3b9cf69179f1;
    constexpr uintptr_t TEXT_STYLE_VT_SET_ALIGN   = 0x30; // void(style, uint8_t), horizontal
    constexpr uint8_t   TEXT_ALIGN_RIGHT          = 2;    // 0 left, 1 center
    constexpr uintptr_t WIDGET_VT_SET_VISIBLE     = 0x18; // void(widget, bool)
    constexpr uintptr_t WIDGET_VT_STRETCHED_A     = 0x40; // bool(widget), one per direction
    constexpr uintptr_t WIDGET_VT_STRETCHED_B     = 0x48;
    // void(widget, const length*, x4): space kept free inside the widget's edges. Same order as the
    // getters, length*(widget, length* out): left, right, top, bottom.
    constexpr uintptr_t WIDGET_VT_SET_INSETS      = 0x58;
    constexpr uintptr_t WIDGET_VT_INSETS[]        = {0x60, 0x68, 0x70, 0x78};
    constexpr uint8_t   LENGTH_UNIT_OWN_WIDTH     = 0; // a share of the widget's width
    // One per direction: void(widget, const alignment*) and const alignment*(widget).
    struct WidgetAlignment {
        uintptr_t set;
        uintptr_t get;
    };
    constexpr WidgetAlignment WIDGET_ALIGNMENTS[] = {{0x80, 0x88}, {0x90, 0x98}};
    constexpr uintptr_t WIDGET_VT_COPY            = 0xa8; // widget**(widget, widget** out)
    constexpr uintptr_t PLACED_WIDGET_VT_PARENT   = 0x08; // parent**(placed widget, parent** out)
    // iterator*(container, iterator* out, widget** given): takes the widget and clears `given`.
    constexpr uintptr_t CONTAINER_VT_ADD          = 0x08;
    constexpr uintptr_t CONTAINER_VT_CHILDREN     = 0x50; // range*(container)
    constexpr uintptr_t RANGE_VT_BEGIN            = 0x08; // void(range, iterator* out)
    constexpr uintptr_t RANGE_VT_END              = 0x10; // void(range, iterator* out)
    constexpr uintptr_t ITERATOR_VT_DESTROY       = 0x00; // void*(iterator, int free memory)
    constexpr uintptr_t ITERATOR_VT_GET           = 0x08; // void(iterator, void** child)
    constexpr uintptr_t ITERATOR_VT_NEXT          = 0x18; // void(iterator)
    constexpr uintptr_t ITERATOR_VT_DIFFERS       = 0x20; // bool(iterator, const iterator*)
    constexpr size_t    ITERATOR_SIZE             = 0x30; // starts with a pointer to the object
    constexpr uint64_t  SERIES_PANEL_TYPE_ID      = 0x1545f2abccaa3721;
    constexpr uintptr_t SERIES_PANEL_PLAY_BUTTON  = 0x3c0; // "button_play"
    // void(panel): that button's handler, overridden by every kind of series. Opens the car list
    // and waits for it.
    constexpr uintptr_t SERIES_PANEL_VT_PLAY      = 0xc0;
    constexpr uintptr_t MAIN_MENU_SCREEN_VTABLE_RVA = 0x62cb190;
    constexpr uintptr_t MAIN_MENU_BACKGROUND_VTABLE_RVA = 0x62d8060;

    // ---- Multiplayer results ----
    // void(row): fills one row of the results. The game picks the "lattency_icon_*" in it from the
    // player's latency level.
    constexpr uintptr_t FILL_RESULT_ROW_RVA  = 0x29e6790;
    constexpr uintptr_t RESULT_ROW_PLAYER    = 0x18;
    constexpr uintptr_t RESULT_ROW_USER_INFO = 0xa8;
    constexpr uintptr_t RESULT_ROW_LATENCY_ICONS[] = {0x80, 0x88, 0x90}; // good, bad, very bad
    constexpr uintptr_t USER_INFO_NAME_LABEL = 0x08;
    // void(widget, opponent): fills one opponent of the multiplayer loading screen. The opponent
    // starts with the name, a string*.
    constexpr uintptr_t FILL_OPPONENT_RVA    = 0x2b5c410;
    constexpr uintptr_t OPPONENT_USER_INFO   = 0x1d0; // see USER_INFO_NAME_LABEL
    constexpr uintptr_t LABEL_VT_SET_TEXT    = 0x10; // void(label, string*): shown as it is
    // Entries of the player's virtual base table, relative to the player.
    constexpr uintptr_t PLAYER_INFO_ENTRY    = 0x0c;
    constexpr uintptr_t PLAYER_INFO_VT_NAME  = 0x00; // const string*(info)
    constexpr uintptr_t PLAYER_LATENCY_ENTRY = 0x10;
    // int64_t*(latency, int64_t* out), microseconds. Slot 0x08 is a second, always lower value;
    // slot 0x20 the level: 0 good, 1 bad, 2 very bad.
    constexpr uintptr_t LATENCY_VT_PING      = 0x00;
    constexpr uintptr_t LATENCY_VT_MEASURED  = 0x10; // bool(latency)

    // Pointer to a pointer to the table of all game strings.
    constexpr uintptr_t STRING_DB_RVA        = 0x6d9cd08;
    // void(table, const char* text, string* out). Release the string afterwards.
    constexpr uintptr_t CREATE_STRING_RVA    = 0x2b67ce0;

    // ---- Interned strings ----
    // Layout from the function that adds one (sub_142b6f1a0).
    constexpr uintptr_t GAME_STRING_LENGTH = 0x00; // uint32_t
    constexpr uintptr_t GAME_STRING_TEXT   = 0x18;

    // RaceStats: finishing position, 1 = first, 0 = none.
    constexpr uintptr_t RACE_STATS_POSITION = 0x00;
    // Everything before the first field that owns memory.
    constexpr size_t RACE_STATS_PLAIN_SIZE = 0xd0;
    // RaceStats: optional variant with the results only one game mode has.
    constexpr uintptr_t RACE_STATS_MODE         = 0xe8;
    constexpr uintptr_t RACE_STATS_MODE_TYPE    = 0x100;
    constexpr uintptr_t RACE_STATS_MODE_PRESENT = 0x104;
    // Where each mode type keeps its "won" byte, from the table filled in sub_1437e0cf0.
    // Classic races have none: there, winning is finishing first.
    constexpr uint8_t RACE_MODE_CLASSIC       = 1;
    constexpr uint8_t RACE_MODE_WON_OFFSETS[] = { 8, 0, 4, 8, 2, 2, 0, 0, 0, 1 };
    constexpr size_t  RACE_MODE_COUNT = sizeof(RACE_MODE_WON_OFFSETS) / sizeof(RACE_MODE_WON_OFFSETS[0]);
    // RaceStats field of each stat id, from the switch in sub_1437e0f40.
    constexpr uint16_t RACE_STAT_OFFSETS[] = {
        0x04, 0x08, 0x10, 0x14, 0x18, 0x1c, 0x20, 0x24, 0x30, 0x34, 0x40, 0x44, 0x8c, 0xb8,
        0xc0, 0xb4, 0x54, 0x70, 0x6c, 0x5c, 0x84, 0x0c, 0x9c, 0xa0, 0xa4, 0xa8, 0xac, 0xb0,
    };
    constexpr size_t RACE_STAT_COUNT = sizeof(RACE_STAT_OFFSETS) / sizeof(RACE_STAT_OFFSETS[0]);
    // Goals give these three (nitro, air and race time) in ms, the stats hold microseconds.
    constexpr uint8_t RACE_STAT_FIRST_TIME = 0x0d;
    constexpr uint8_t RACE_STAT_LAST_TIME  = 0x0f;
    // The finish stats end in the request's anticheat section: "evidences" here, honeypots at
    // +0x138, an 8-byte hash at +0x150. Recorded for the layout, read by none of the code.
    constexpr uintptr_t RACE_STATS_EVIDENCES = 0x120;

    // ---- Reward claims ----
    // int64_t(service, vector<uint8_t>* ids, bool withCombo, callback)
    constexpr uintptr_t CLAIM_DAILY_TASKS_RVA = 0x1ecabe0;
    // int64_t(service, callback)
    constexpr uintptr_t CLAIM_ALL_MISSIONS_RVA = 0x1ec9fe0;
    // void(menu): decides whether the main menu's "!" is shown, from the claimable daily
    // goals and challenges.
    constexpr uintptr_t UPDATE_REWARD_BADGE_RVA = 0x22d5bb0;
    constexpr uintptr_t MENU_PROVIDER           = 0x318;
    constexpr uintptr_t PROVIDER_VTABLE_RVA     = 0x63c8fa8;
    // void(provider): destructor of the object that owns the models below.
    constexpr uintptr_t DESTROY_PROVIDER_RVA  = 0x167e870;
    constexpr uintptr_t PROVIDER_ROOT         = 0x100;
    constexpr uintptr_t PROVIDER_VT_PROFILE   = 0xc8;  // void(provider, out)
    constexpr uintptr_t PROVIDER_VT_DAILY     = 0x108; // void(provider, out)
    constexpr uintptr_t ROOT_VT_SERVICES      = 0x48;  // void(root, out)
    constexpr uintptr_t SERVICES_VT_DAILY     = 0x18;  // void(services, out)
    constexpr uintptr_t SERVICES_VT_MISSIONS  = 0x30;  // void(services, out)
    constexpr uintptr_t DAILY_TASKS            = 0x120; // vector of task pointers
    constexpr uintptr_t DAILY_VT_COMBO_STATE   = 0x20;  // int(): 1 claimable, 2 claimed
    constexpr uintptr_t DAILY_VT_CAN_CLAIM_ALL = 0x80;  // bool()
    constexpr uintptr_t DAILY_TASK_VT_ID       = 0x18;  // uint8_t()
    constexpr uintptr_t DAILY_TASK_VT_STATE    = 0x30;  // int(): 2 claimable
    constexpr uintptr_t MISSIONS_VT_SLOT       = 0x78;  // void(missions, out, int8_t slot)
    constexpr uintptr_t MISSION_VT_STATE       = 0x40;  // int(): 1 claimable
    constexpr uintptr_t CLAIM_RESULT_ACCEPTED  = 0x38;  // bool in the callback's argument
    constexpr uintptr_t CLAIM_RESULT_ERROR     = 0x40;  // when refused
    constexpr uintptr_t CLAIM_RESULT_HAS_ERROR = 0x488; // bool
    // string*(error, string* out): "Code: {}, Inner: {}", as the game logs it.
    constexpr uintptr_t PRINT_ERROR_RVA        = 0xa9e830;
    constexpr uintptr_t RELEASE_STRING_RVA     = 0x26c050; // void(string*)

    // ---- Credits multiplier ----
    // The end-race screen ("miss_out_button", sub_1422a9990) runs a state machine; its
    // offer panel holds the CLAIM button ("ads_replacement_button", sub_1426a2cb0).
    // void(screen): the panel has finished appearing; picks the next state.
    constexpr uintptr_t ENDRACE_PANEL_SHOWN_RVA  = 0x22a7cb0;
    // bool(screen): the offer can be claimed without an ad and some are left.
    constexpr uintptr_t ENDRACE_CAN_CLAIM_RVA    = 0x22a79a0;
    // void(screen, bool claimed)
    constexpr uintptr_t ENDRACE_CLAIM_RESULT_RVA = 0x22a7b20;
    constexpr uintptr_t ENDRACE_STATE            = 0x320;
    constexpr int32_t   ENDRACE_STATE_CLAIMABLE  = 4;
    // int32_t: the extra credits, on top of the race's own. Set just before the claim's result.
    constexpr uintptr_t ENDRACE_BONUS_CREDITS    = 0x33c;
    constexpr uintptr_t ENDRACE_OFFER_PANEL      = 0x458;
    constexpr uintptr_t OFFER_CLAIM_BUTTON       = 0x238;
    // void(button): the button's own click handler.
    constexpr uintptr_t CLAIM_BUTTON_CLICK_RVA   = 0x26a49d0;
    constexpr uintptr_t CLAIM_BUTTON_ALLOWANCE   = 0x290;
    constexpr uintptr_t CLAIM_BUTTON_CONNECTION  = 0x298;
    constexpr uintptr_t ALLOWANCE_VT_NEEDS_POPUP = 0x20; // bool()
    constexpr uintptr_t CONNECTION_VT_STATE      = 0x08; // int()
    constexpr int32_t   CONNECTION_OFFLINE       = 2;
    // The offer panel with the moving needle; the screen has two other panels without one.
    constexpr uintptr_t GAUGE_PANEL_VTABLE_RVA   = 0x64bfb68;
    constexpr uintptr_t GAUGE_PANEL_GAUGE        = 0x318;
    constexpr uintptr_t GAUGE_VTABLE_RVA         = 0x6744c58;
    constexpr uintptr_t GAUGE_VT_STOP            = 0x20; // void()
    constexpr uintptr_t GAUGE_VT_MULTIPLIER      = 0x30; // int(): of the segment under the needle
    constexpr uintptr_t GAUGE_MOVED              = 0x08; // signal that draws the needle
    constexpr uintptr_t GAUGE_CONFIG             = 0x38;
    constexpr uintptr_t GAUGE_NEEDLE             = 0x54; // float, 0..1
    constexpr uintptr_t GAUGE_SEGMENTS           = 0x08; // begin and end, in the config
    constexpr uintptr_t GAUGE_SEGMENT_STRIDE     = 0x08;
    constexpr uintptr_t GAUGE_SEGMENT_SIZE       = 0x04; // float, share of the gauge
    // void(signal, float*)
    constexpr uintptr_t EMIT_FLOAT_RVA           = 0x2e02d0;

    // ---- Card packs ----
    // The popups' own handlers wait for the server on the game thread, so these are the
    // requests underneath. Each holds its name as a string: BuyGachaBox,
    // ClaimLevelUpGachaBoxes, MiscellaneousClaimAdsReplacement.
    // int64_t(service, uint8_t box, int count, uint8_t, uint8_t, uint16_t*, callback)
    constexpr uintptr_t BUY_PACK_RVA            = 0x1ebfa40;
    constexpr uintptr_t PACK_SERVICE_VT_BUY     = 0x08;
    // int64_t(service, {uint16_t level, bool set}*, int count, callback)
    constexpr uintptr_t CLAIM_LEVEL_PACK_RVA    = 0x1ecbf00;
    constexpr uintptr_t PACK_SERVICE_VT_LEVEL   = 0x28;
    // int64_t(service, uint8_t kind, options*, callback)
    constexpr uintptr_t CLAIM_WITHOUT_AD_RVA    = 0x1efb310;
    constexpr uintptr_t MISSIONS_SERVICE_VT_AD  = 0x48;
    constexpr uintptr_t SERVICES_VT_PACKS       = 0x40;  // void(services, out)
    // The request of the daily VIP pack, ClaimDailyVIPFreeGift.
    // int64_t(service, callback)
    constexpr uintptr_t CLAIM_VIP_PACK_RVA      = 0x1ecaf10;
    constexpr uintptr_t VIP_SERVICE_VT_CLAIM    = 0x08;
    constexpr uintptr_t SERVICES_VT_VIP         = 0xe0;  // void(services, out)
    constexpr uintptr_t PROVIDER_VT_VIP         = 0x208; // void(provider, out)
    constexpr uintptr_t VIP_VTABLE_RVA          = 0x63f69a0;
    constexpr uintptr_t VIP_VT_PACK_READY       = 0x80;  // bool(): its timer has run out
    constexpr uintptr_t VIP_VT_PACK_UNLOCKED    = 0x88;  // bool(): the VIP level has a pack
    // bool(classicPack): its timer has run out.
    constexpr uintptr_t CLASSIC_PACK_READY_RVA  = 0x17c6e70;
    // void(classicPack, out): the box for the current garage level.
    constexpr uintptr_t CLASSIC_PACK_BOX_RVA    = 0x17c6960;
    constexpr uintptr_t BOX_VT_ID               = 0x38;  // uint8_t(), first virtual base
    constexpr uintptr_t PROVIDER_VT_ALLOWANCE   = 0x78;  // void(provider, out)
    constexpr uintptr_t PROVIDER_VT_PACKS       = 0xa8;  // void(provider, out)
    constexpr uintptr_t PACKS_VT_LOCKED         = 0x60;  // bool()
    constexpr uintptr_t PACKS_VT_BONUS          = 0xb8;  // void(packs, out)
    constexpr uintptr_t PACKS_VT_PREMIUM        = 0xd0;  // void(packs, out, level*, stage*)
    constexpr uintptr_t PACKS_VT_CLASSIC        = 0xd8;  // void(packs, out)
    constexpr uintptr_t PACKS_VT_FIND           = 0xe8;  // void(packs, out, const int32_t* id): null if unknown
    constexpr uintptr_t PACK_VT_NAME            = 0x28;  // int32_t*(pack, out): a text id
    constexpr uintptr_t PREMIUM_PACK_PRICE      = 0x88;
    constexpr uintptr_t PRICE_VT_COUNT          = 0x48;  // int()
    constexpr uintptr_t PROFILE_VT_GARAGE_LEVEL = 0x80;  // uint16_t*(profile, out)
    constexpr uintptr_t PROFILE_VT_STAGE        = 0xb0;  // uint16_t*(profile, out, level*)
    constexpr uintptr_t PROFILE_VT_LAST_CLAIMED = 0xd0;  // uint16_t*(profile, out)
    // bool(profile, level*, stage*): that level's free Premium Pack was claimed.
    constexpr uintptr_t PROFILE_VT_CLAIMED      = 0xd8;
    constexpr uintptr_t PROFILE_VT_TUTORIAL     = 0x100; // int(profile, id): 0 not done
    constexpr int32_t   TUTORIAL_CLASSIC_PACK   = 0x16;
    constexpr int32_t   TUTORIAL_PREMIUM_PACK   = 0x17;
    constexpr uintptr_t ALLOWANCE_VT_ACTIVE     = 0x18;  // bool(): replaces ads
    constexpr uintptr_t ALLOWANCE_VT_LEFT       = 0x30;  // int(allowance, uint8_t kind)
    // Both checks only read ALLOWANCE_STATE, and no other class shares their code.
    constexpr uintptr_t ALLOWANCE_ACTIVE_RVA      = 0x1a6a480;
    constexpr uintptr_t ALLOWANCE_NEEDS_POPUP_RVA = 0x1a6ab10;
    // int32_t: 2 allowed, 3 switched off, else blocked by a linked platform that has ads.
    constexpr uintptr_t ALLOWANCE_STATE           = 0xe4;
    constexpr int32_t   ALLOWANCE_BLOCKED         = 0;  // claiming opens the popup
    constexpr int32_t   ALLOWANCE_BLOCKED_HIDDEN  = 1;  // the offers are not shown
    constexpr uint8_t   ALLOWANCE_DAILY_EVENT_TICKETS   = 0;
    constexpr uint8_t   ALLOWANCE_SPECIAL_EVENT_TICKETS = 1;
    constexpr uint8_t   ALLOWANCE_FUEL_REFILL   = 3;
    constexpr uint8_t   ALLOWANCE_BONUS_PACK    = 4;
    constexpr uintptr_t MENU_CONTEXT            = 0x1b0;
    constexpr uintptr_t CONTEXT_ADS             = 0xf8;
    constexpr uintptr_t CONTEXT_PROVIDER        = 0x128;
    constexpr uintptr_t ADS_VT_AVAILABLE        = 0x18;  // bool()

    // ---- Legend Season ----
    constexpr uintptr_t PROVIDER_VT_SEASONS      = 0x128; // void(provider, out)
    constexpr uintptr_t SEASONS_VT_CURRENT       = 0x18;  // void(seasons, out): null when none runs
    constexpr uintptr_t SEASONS_VTABLE_RVA       = 0x63f5110;
    // vector of season pointers: the Legend Season and every event pass. It sits before the
    // interface the provider hands out.
    constexpr ptrdiff_t SEASONS_LIST             = -0x1b8;
    constexpr uintptr_t SEASON_VTABLE_RVA        = 0x6422c68;
    constexpr uintptr_t SEASON_VT_ID             = 0x18;  // void(season, string* out), counted
    constexpr uintptr_t SEASON_VT_RUNNING        = 0x60;  // bool()
    // bool(): some tier's reward can be claimed; shows the CLAIM NOW button.
    constexpr uintptr_t SEASON_VT_CLAIMABLE      = 0x1d0;
    constexpr uintptr_t SERVICES_VT_SEASON       = 0x68;  // void(services, out)
    // int64_t(service, string* id, bool, callback): releases id. Holds the string
    // SeasonPassClaimPendingRewards. The slot before it buys tiers with tokens.
    constexpr uintptr_t CLAIM_SEASON_REWARDS_RVA = 0x1f3e4d0;
    constexpr uintptr_t SEASON_SERVICE_VT_CLAIM  = 0x10;
    // The missions come in episodes, each with a reward for finishing it. Both requests release
    // the season id. int64_t(service, string* id, uint8_t* episode, callback). Holds the string
    // SeasonPassClaimEpisodePartialCompletionRewards.
    constexpr uintptr_t CLAIM_EPISODE_RVA                = 0x1f3dbe0;
    constexpr uintptr_t SEASON_SERVICE_VT_CLAIM_EPISODE  = 0x18;
    // int64_t(service, string* id, callback): the reward for finishing every episode. Holds the
    // string SeasonPassClaimEpisodesCompletionRewards.
    constexpr uintptr_t CLAIM_ALL_EPISODES_RVA           = 0x1f3e060;
    constexpr uintptr_t SEASON_SERVICE_VT_CLAIM_ALL_EPISODES = 0x20;
    constexpr uintptr_t SEASON_EPISODES                  = 0x270; // vector of episode pointers
    // uint8_t(): the saved field episodesCompletionRewardsState.
    constexpr uintptr_t SEASON_VT_ALL_EPISODES_STATE     = 0x180;
    constexpr uintptr_t EPISODE_VTABLE_RVA               = 0x642bad8;
    constexpr uintptr_t EPISODE_VT_ID                    = 0x08;  // uint8_t*(episode, out), from 0
    constexpr uintptr_t EPISODE_VT_STATE                 = 0x28;  // uint8_t(): 2 is claimed
    constexpr uint8_t   EPISODE_CLAIMABLE                = 1;

    // void(task, result*): shows the "TIER NOW UNLOCKED" popup when a new tier was reached.
    // A zero byte in the result means nothing was shown.
    constexpr uintptr_t SHOW_TIER_POPUP_RVA      = 0xb4cb30;
    constexpr uintptr_t TIER_POPUP_TASK_SEASON   = 0x10;
    constexpr uintptr_t TIER_POPUP_RESULT_SHOWN  = 0x08;
    // optional<int>*(season, out): the event a special pass belongs to, empty for the
    // Legend Season. The flag is at +4.
    constexpr uintptr_t SEASON_VT_EVENT          = 0x20;
    constexpr uintptr_t SEASON_TIERS             = 0x288; // vector of tier pointers
    constexpr uintptr_t TIER_VTABLE_RVA          = 0x642bbd0;
    constexpr uintptr_t TIER_TRACKS[]            = { 0x48, 0x50 }; // free, paid
    constexpr uintptr_t TRACK_VTABLE_RVA         = 0x642ef08;
    constexpr uintptr_t TRACK_REWARDS            = 0x38;  // pointer to a vector of rewards
    // uint8_t. SEASON_VT_CLAIMABLE looks for these two values on both tracks.
    constexpr uintptr_t TRACK_STATE              = 0x40;
    constexpr uint8_t   TRACK_CLAIMABLE          = 1;
    constexpr uint8_t   TRACK_CLAIMABLE_OTHER    = 2;
    // A tier's reward. sub_14147bba0 picks its picture by the type, and the functions next to
    // it pick the name. Types 10 to 12 are bonuses of the pass itself.
    constexpr uintptr_t TIER_REWARD_STRIDE       = 0x1e0;
    constexpr uintptr_t TIER_REWARD_ID           = 0x00;  // int32_t: the car, currency or pack
    constexpr uintptr_t TIER_REWARD_TYPE         = 0x1d0; // uint8_t
    constexpr uintptr_t TIER_REWARD_AMOUNT       = 0x1d8; // int32_t
    constexpr uint8_t   TIER_REWARD_BLUEPRINTS       = 0;
    constexpr uint8_t   TIER_REWARD_CAR_KEY          = 1;
    constexpr uint8_t   TIER_REWARD_CURRENCY         = 2;
    constexpr uint8_t   TIER_REWARD_DECAL            = 3;
    constexpr uint8_t   TIER_REWARD_EMOJI            = 4;
    constexpr uint8_t   TIER_REWARD_IMPORT_PARTS     = 5;
    constexpr uint8_t   TIER_REWARD_WILDCARDS        = 7;
    constexpr uint8_t   TIER_REWARD_OVERCLOCK_CHIPS  = 8;
    constexpr uint8_t   TIER_REWARD_CARD_PACK        = 9;
    constexpr uint8_t   TIER_REWARD_EPIC_WILDCARD    = 14;
    constexpr uint8_t   TIER_REWARD_VIP_POINTS       = 15;
    constexpr uint8_t   TIER_REWARD_ULTIMATE_STAR_UP = 17;

    // ---- Career ----
    // The round nodes between events. The game calls them satellites, and each belongs to
    // the event before it: the request takes that event's id.
    constexpr uintptr_t CONTEXT_GAME_MODES           = 0x130;
    constexpr uintptr_t MODES_VTABLE_RVA             = 0x629f068;
    constexpr uintptr_t MODES_VT_CAREER              = 0x18;  // void(modes, out)
    constexpr uintptr_t CAREER_VTABLE_RVA            = 0x6287000;
    constexpr uintptr_t CAREER_SEASONS               = 0xd8;  // vector of season pointers
    constexpr uintptr_t CAREER_SEASON_VTABLE_RVA     = 0x63cb5d8;
    constexpr uintptr_t CAREER_SEASON_EVENTS         = 0x68;  // vector of event pointers
    constexpr uintptr_t CAREER_EVENT_VTABLE_RVA      = 0x63cb308;
    constexpr uintptr_t EVENT_DEFINITION             = 0x88;  // definition**
    constexpr uintptr_t EVENT_DEFINITION_GOALS       = 0x1c8; // vector of 0x20-byte goals
    constexpr uintptr_t EVENT_VT_ID                  = 0x0;   // int32_t*(event, out)
    constexpr uintptr_t EVENT_VT_SATELLITE_REWARD    = 0x50;  // optional<reward>*()
    constexpr uintptr_t EVENT_VT_HAS_SATELLITE       = 0x88;  // bool()
    constexpr uintptr_t EVENT_VT_SATELLITE_CLAIMABLE = 0x90;  // bool()
    constexpr uintptr_t EVENT_VT_SATELLITE_CLAIMED   = 0x98;  // bool()
    // A reward. sub_142417be0 picks the text of its label by the type.
    constexpr uintptr_t REWARD_ID      = 0x00;  // int32_t: the car or currency, a byte in some types
    constexpr uintptr_t REWARD_TYPE    = 0x10;  // uint8_t, the bytes after it are not cleared
    constexpr uintptr_t REWARD_AMOUNT  = 0x18;  // int32_t
    constexpr uintptr_t REWARD_PRESENT = 0x28;  // bool, the optional's flag
    constexpr int32_t   REWARD_BLUEPRINTS       = 0;
    constexpr int32_t   REWARD_CAR_KEY          = 1;
    constexpr int32_t   REWARD_CURRENCY         = 2;
    constexpr int32_t   REWARD_EMOJI            = 4;
    constexpr int32_t   REWARD_IMPORT_PARTS     = 5;
    constexpr int32_t   REWARD_WILDCARDS        = 7;
    constexpr int32_t   REWARD_OVERCLOCK_CHIPS  = 8;
    constexpr int32_t   REWARD_CARD_PACK        = 9;
    constexpr int32_t   REWARD_REPUTATION       = 10;
    constexpr int32_t   REWARD_EPIC_WILDCARD    = 13;
    constexpr int32_t   REWARD_ULTIMATE_STAR_UP = 16;
    constexpr uintptr_t SERVICES_VT_CAREER           = 0x10;  // void(services, out)
    // int64_t(service, const int32_t* id, callback). Holds the string ClaimSatelliteReward.
    constexpr uintptr_t CLAIM_SATELLITE_REWARD_RVA        = 0x1ecc870;
    constexpr uintptr_t CAREER_SERVICE_VT_CLAIM_SATELLITE = 0x20;

    // ---- Race mode explanations ----
    // The "A24_HINT_*" screens. bool(car selection), vtable slot 0x3a8 of every car selection
    // screen: shows the explanation of the race's mode if it is still wanted. False goes back.
    constexpr uintptr_t HINT_MAY_START_RVA           = 0x24f80b0;
    // bool(settings): hasToShowBreakThroughPopup and hasToShowMoneyRunPopup, the only two asked
    // for outside of the function above.
    constexpr uintptr_t HINT_BREAKTHROUGH_ACTIVE_RVA = 0x1664a10;
    constexpr uintptr_t HINT_MONEY_RUN_ACTIVE_RVA    = 0x1664a90;

    // ---- Underpowered car warning ----
    // bool(config): the setting isUnderPoweredCarPopupActive.
    constexpr uintptr_t UNDERPOWERED_WARNING_ACTIVE_RVA = 0x1665eb0;
    // The car selection screen's START handler. It asks for the warning's setting, and
    // starts the race directly when that is off.
    constexpr uintptr_t START_CAREER_RACE_RVA           = 0x2871790;
    constexpr uintptr_t START_CAREER_RACE_END_RVA       = 0x28722ad;

    // ---- Career farm ----
    // void(screen, options*): every screen calls it just before it takes over the input.
    constexpr uintptr_t SCREEN_OPENED_RVA    = 0x9e3970;
    constexpr int32_t   SCREEN_STATE_APPEARING = 1;
    constexpr int32_t   SCREEN_STATE_SHOWN     = 2;
    constexpr int32_t   SCREEN_STATE_LEAVING   = 3;  // 4 once it is hidden
    // void(screen, state): runs when a screen is covered or shown again, without the above.
    constexpr uintptr_t SCREEN_STATE_RVA     = 0x9e3ec0;
    // void(screen): every screen's result ends up here when it closes.
    constexpr uintptr_t SCREEN_CLOSING_RVA   = 0x9e3cd0;
    // bool(screen): it takes input, so no popup is above it. The game's own test on a click.
    // It crashes on purpose when the screen's window has no content yet.
    constexpr uintptr_t SCREEN_CLICKABLE_RVA = 0x9d7b70;
    constexpr uintptr_t SCREEN_WINDOW         = 0x148;
    constexpr uintptr_t WINDOW_CONTENT        = 0x10;
    // size_t(loop): how many nested message loops run, and how many of them stay open. The
    // frame message asks right before its frame, the one place where opening a screen is
    // allowed: "Recursion is only allowed while dispatching messages".
    constexpr uintptr_t LOOP_DEPTH_RVA        = 0x291bd0;
    constexpr uintptr_t LOOP_DEPTH_OPEN_RVA   = 0x292600;
    constexpr uintptr_t LOOP_FRAME_RETURN_RVA = 0x282b1b;
    constexpr uintptr_t SCREEN_VT_KEY        = 0xa8;  // void(screen): the back key
    // Buttons: virtual base table, and in it the offset of the base that knows their state.
    constexpr uintptr_t BUTTON_BASES           = 0x08;
    constexpr uintptr_t BUTTON_BASES_STATE     = 0x08; // int32_t, from BUTTON_BASES
    constexpr uintptr_t BUTTON_STATE_VT_SHOWN  = 0x20; // bool()
    constexpr uintptr_t BUTTON_STATE_VT_ACTIVE = 0x28; // bool()
    // Key handlers of the results screens. Each presses NEXT, but only while it is active.
    constexpr uintptr_t RESULTS_KEY_RVA         = 0xf268b0;
    constexpr uintptr_t RESULTS_NEXT_STATE      = 0x328; // the state base itself
    constexpr uintptr_t RESULTS_GENERIC_KEY_RVA = 0x2292ee0;
    constexpr uintptr_t RESULTS_GENERIC_NEXT    = 0x318;
    constexpr uintptr_t RESULTS_DISQUALIFIED_KEY_RVA = 0xbb3520;
    constexpr uintptr_t RESULTS_DISQUALIFIED_NEXT    = 0x320;
    constexpr uintptr_t RESULTS_EVENT_KEY_RVA   = 0x233a480;
    constexpr uintptr_t RESULTS_EVENT_NEXT      = 0x348;
    constexpr uintptr_t RESULTS_ESCAPED_KEY_RVA = 0x2839170;
    constexpr uintptr_t RESULTS_ESCAPED_STATE   = 0x320; // the state base itself
    constexpr uintptr_t RESULTS_REWARDS_KEY_RVA = 0x22a7ad0; // the credits multiplier's screen
    constexpr uintptr_t RESULTS_REWARDS_NEXT    = 0x4a0;
    // "Congratulations! You've received these rewards", after a race that won some.
    constexpr uintptr_t RECEIVED_KEY_RVA        = 0x2924a00;
    constexpr uintptr_t RECEIVED_NEXT           = 0x2e8; // hidden until every reward was shown
    constexpr uintptr_t MAP_SCREEN_VTABLE_RVA   = 0x62e6898;
    constexpr uintptr_t MAP_PLAY_BUTTON         = 0x2d0;
    constexpr uintptr_t MAP_ITEMS_BEGIN         = 0x370;
    constexpr uintptr_t MAP_ITEMS_END           = 0x378;
    constexpr uintptr_t MAP_ITEMS_STRIDE        = 0x30; // starts with the item
    // The rest of an entry, null for an event without a reward.
    constexpr uintptr_t MAP_ENTRY_REWARD        = 0x10; // the reward's widget
    constexpr uintptr_t MAP_ENTRY_CLAIM_ANIMATION = 0x20;
    constexpr uintptr_t ANIMATION_VT_TO_END     = 0x30; // void(animation)
    constexpr uintptr_t MAP_REWARD_EVENT        = 0x1f0;
    constexpr uintptr_t MAP_REWARD_STATE        = 0x240; // int32_t: 0 locked, 1 open, 2 claimed
    constexpr int32_t   MAP_REWARD_CLAIMED      = 2;
    // void(widget, int32_t state). sub_140bf3940 sets every reward of the map with it, but only
    // when the map is created. The game then keeps the map until it exits.
    constexpr uintptr_t MAP_REWARD_SET_STATE_RVA = 0xf4d3b0;
    constexpr uintptr_t MAP_SELECTED            = 0x388;
    // The map's own search for the next event (sub_140bea140) skips events that are locked
    // or have every flag, and takes one this service says yes to only when nothing else is left.
    constexpr uintptr_t MAP_EVENT_SERVICE       = 0x338;
    constexpr uintptr_t EVENT_SERVICE_VT_LATER  = 0x88;    // bool(service, const int32_t* event id)
    constexpr uintptr_t EVENT_VT_LOCKED         = 0x70;    // bool(event)
    constexpr uintptr_t EVENT_VT_ALL_FLAGS      = 0x78;    // bool(event)
    constexpr uintptr_t MAP_SELECT_RVA          = 0xbed500; // void(map, item*)
    // The animation that unlocks events after a race, null at first. The game's own input
    // handler (sub_140bf48c0) selects nothing until its done byte is set.
    constexpr uintptr_t MAP_ANIMATION           = 0x3c0;
    constexpr uintptr_t MAP_ANIMATION_DONE      = 0x3d0;
    constexpr uintptr_t MAP_ITEM_EVENT          = 0x228;
    // void(map): the play button's handler. Opens the car list and waits for it.
    constexpr uintptr_t MAP_PLAY_CLICK_RVA      = 0xbeac40;
    // "You have all the flags for this event", between the map and the car list.
    constexpr uintptr_t REPLAY_POPUP_VTABLE_RVA = 0x6477a18;
    // void(popup): "button_play_anyway". Its sibling goes to the next event instead.
    constexpr uintptr_t REPLAY_ANYWAY_CLICK_RVA = 0x2472bf0;
    constexpr uintptr_t CAR_LIST_VTABLE_RVA     = 0x64772f0;
    constexpr uintptr_t CAR_LIST_CARS_BEGIN     = 0x788; // pointers to the cars shown
    constexpr uintptr_t CAR_LIST_CARS_END       = 0x790;
    // Set by the car's constructor (sub_14207e230). Every car of the garage is of this class.
    constexpr uintptr_t LISTED_CAR_VTABLE_RVA   = 0x6426dd0;
    constexpr uintptr_t LISTED_CAR_IS_OWNED_RVA = 0x207f510; // what LISTED_CAR_VT_OWNED holds
    constexpr uintptr_t LISTED_CAR_VT_ID        = 0x18;  // int32_t*(car, out)
    constexpr uintptr_t LISTED_CAR_VT_CLASS     = 0x20;  // uint8_t(car): A, B, C, D, S
    constexpr uintptr_t LISTED_CAR_VT_OWNED     = 0x40;  // bool(car)
    // bool(car): a part can be assembled now. Always false for a car that is not built from parts.
    constexpr uintptr_t LISTED_CAR_VT_PART_READY = 0x60;
    constexpr uintptr_t LISTED_CAR_PROFILE      = 0x308;
    // {entry*, bool found}*(profile, out, const int32_t* car id): the player's data on a car.
    constexpr uintptr_t FIND_PROFILE_CAR_RVA    = 0x3836ca0;
    constexpr uintptr_t PROFILE_CAR_BLUEPRINTS  = 0x118; // int32_t
    constexpr uintptr_t PROFILE_CAR_ASSEMBLED   = 0x120; // int32_t: "unlockedAssemblyBlueprints"
    constexpr uintptr_t LISTED_CAR_VT_UNLOCK_BLUEPRINTS = 0xf0; // void(car, optional<int>* out)
    constexpr uintptr_t LISTED_CAR_VT_FREE_TRY  = 0x90;  // bool(car): lent by the event
    constexpr uintptr_t LISTED_CAR_VT_STATS     = 0xb0;  // void**(car, out)
    // Event car lists wrap each car in this class, which alone knows whether it is lent.
    constexpr uintptr_t EVENT_CAR_VTABLE_RVA       = 0x63cf2e0;
    constexpr uintptr_t EVENT_CAR_STATS_VTABLE_RVA = 0x63fa908; // same slots as the car's stats
    constexpr uintptr_t CAR_STATS_VT_RANK       = 0xa8;  // uint16_t*(stats, out)
    constexpr uintptr_t CAR_STATS_VT_BLUEPRINTS        = 0x18; // int32_t*(stats, out): owned
    constexpr uintptr_t CAR_STATS_VT_BLUEPRINTS_NEEDED = 0x28; // void(stats, optional<int>* out)
    constexpr uintptr_t CAR_STATS_VT_STAR_UP_TIER      = 0x50; // void(stats, uint8_t* out): stars
    constexpr uintptr_t CAR_STATS_VTABLE_RVA           = 0x642ca70;
    // uint8_t*(stats, out): the stage the stars allow. A car you do not own always has 0.
    constexpr uintptr_t CAR_STATS_VT_STAGE_LIMIT       = 0x70;
    constexpr uintptr_t CAR_STATS_VT_CAN_UPGRADE       = 0x80; // bool(stats, stat): stars allow it
    constexpr uintptr_t CAR_STATS_VT_STAT              = 0x100; // void**(stats, out, stat)
    // One upgradable stat: 0 top speed, 1 acceleration, 2 handling, 3 nitro.
    constexpr uintptr_t CAR_STAT_VTABLE_RVA            = 0x642ef98;
    constexpr uintptr_t CAR_STAT_VT_STAGE              = 0x78; // uint8_t*(stat, out)
    // {int32_t amount, int32_t currency, bool present}*(stat, out, const uint8_t* current stage)
    constexpr uintptr_t CAR_STAT_VT_PRICE              = 0x98;
    // Import parts of one rarity: 0 uncommon, 1 rare, 2 epic.
    constexpr uintptr_t CAR_STAT_VT_FREE_PART_SLOTS    = 0xb0; // int32_t*(stat, out, rarity)
    constexpr uintptr_t CAR_STAT_VT_PARTS_OWNED        = 0xb8; // the same, without wildcards
    constexpr uintptr_t CAR_STAT_VT_PARTS_APPLIED      = 0xc0; // the same
    constexpr uintptr_t CAR_STAT_VT_CAN_APPLY_PART     = 0xc8; // bool(stat, rarity)
    constexpr uintptr_t CAR_STAT_VT_PART_PRICE         = 0xe8; // like the stage's, (stat, out, rarity)
    // bool(stat, rarity, uint8_t* tier, int32_t* part id): the first free slot
    constexpr uintptr_t CAR_STAT_VT_NEXT_PART_SLOT     = 0xf8;
    constexpr uintptr_t CAR_STATS_VT_NO_BLUEPRINTS     = 0xf0; // bool(stats): the game hides the count
    constexpr uintptr_t LISTED_CAR_VT_BRAND     = 0x28;  // int32_t*(car, out)
    // The fuel the car's card shows (sub_1425fea20): a red timer while refilling, else "5/6".
    constexpr uintptr_t LISTED_CAR_VT_FUEL      = 0xf8;  // void**(car, out)
    constexpr uintptr_t FUEL_VT_REFILLING       = 0x18;  // bool(fuel)
    constexpr uintptr_t FUEL_VT_REFILL_PRICE    = 0x68;  // void(fuel, out): amount and currency
    constexpr uintptr_t FUEL_VT_CURRENT         = 0x38;  // uint16_t*(fuel, out)
    constexpr uintptr_t FUEL_VT_TOTAL           = 0x40;  // uint16_t*(fuel, out)
    // void(list + CAR_LIST_CLICKS, const int32_t* car id): a click on a car. Opens the
    // screen with the START button and waits for it.
    constexpr uintptr_t CAR_LIST_CLICK_RVA      = 0x2581080;
    constexpr uintptr_t CAR_LIST_CLICKS         = 0x2c0;
    constexpr uintptr_t CAR_SELECTION_VTABLE_RVA = 0x64d2070;
    // "button_play". An empty tank swaps it for "button_skip_maintenance", which opens the
    // refill popup.
    constexpr uintptr_t CAR_SELECTION_START     = 0x6b0;
    constexpr uintptr_t CAR_SELECTION_SKIP      = 0x6b8;
    constexpr uintptr_t CAR_SELECTION_CAR       = 0x4b8;
    // void(screen): the START button's handler, with every check the game makes.
    constexpr uintptr_t CAR_SELECTION_START_CLICK_RVA = 0x24ff3f0;
    // void(screen): opens the refill popup and waits for it. Pays tokens only when the popup
    // answers 0, which its token button alone does.
    constexpr uintptr_t CAR_SELECTION_SKIP_CLICK_RVA  = 0x24fe310;
    // The skip button gets another handler, with another popup, when this is true.
    constexpr uintptr_t CAR_SELECTION_SERVICE         = 0x4b0;
    constexpr uintptr_t CAR_SERVICE_VT_OTHER_REFILL   = 0x320; // bool(service)
    // "A24_MAINTENANCE_POPUP_refill_v9". Its back key answers 3, which pays nothing.
    constexpr uintptr_t REFILL_POPUP_VTABLE_RVA = 0x64d7ac8;
    constexpr uintptr_t REFILL_CLAIM_WIDGET     = 0x3b0; // takes the CLAIM_BUTTON_* offsets
    constexpr uintptr_t REFILL_POPUP_CAR        = 0x320;
    // "button_tokens" in this popup and the two for tickets, and its handlers. All three open
    // the token shop when the balance is too low. This one closes the popup with the answer 0.
    constexpr uintptr_t REFILL_TOKENS_BUTTON    = 0x350;
    constexpr uintptr_t REFILL_TOKENS_CLICK_RVA = 0x28ad4c0;
    // "Please confirm", opened from inside those handlers above a price the server sets. The
    // back key declines.
    constexpr uintptr_t SPEND_POPUP_VTABLE_RVA    = 0x6494838;
    constexpr uintptr_t SPEND_POPUP_YES_CLICK_RVA = 0x10bc020;
    // void**(widget, void** out): the button inside "ads_replacement_button_container".
    constexpr uintptr_t CLAIM_WIDGET_BUTTON_RVA = 0x26a2c70;

    // ---- Daily events ----
    // Slots 0x08 and 0x18 of the service behind these hold the requests. The ones between and
    // after them pay for an autoplay, refill tickets or cheat: never call those.
    // int64_t(service, const id*, const int32_t* car id, int, callback)
    constexpr uintptr_t EVENT_START_RACE_RVA  = 0x1f480f0;
    // Takes the same arguments as the career's.
    constexpr uintptr_t EVENT_FINISH_RACE_RVA = 0x1f46760;
    // int64_t(service, const id*, const int32_t* attemptId, const void* reason, callback). Holds
    // the string TLEventCancelRace.
    constexpr uintptr_t EVENT_CANCEL_RACE_RVA = 0x1f455b0;
    // "A24_TLE_EVENT_HUB_SCREEN_rewards_v2"
    constexpr uintptr_t EVENT_HUB_VTABLE_RVA    = 0x62f9f50;
    constexpr uintptr_t SCREEN_CONTEXT          = 0x10;
    constexpr uintptr_t EVENT_HUB_EVENT         = 0x2c0;
    constexpr uintptr_t EVENT_HUB_CARDS         = 0x478; // vector of solo reward cards
    // "A24_ACTIVATION_HUB_SCREEN_SOLO": one race of an event made of several, with the same cards.
    // Its base class "A24_SPECIAL_EVENT_HUB_SCREEN_SOLO" is used on its own by other such events.
    constexpr uintptr_t ACTIVATION_HUB_VTABLE_RVAS[] = { 0x63766a0, 0x62f8a30 };
    constexpr uintptr_t ACTIVATION_HUB_EVENT      = 0x428;
    constexpr uintptr_t ACTIVATION_HUB_CARDS      = 0x4a0;
    // The pages with the stages: "A24_ACTIVATION_HUB_SCREEN" in two variants, and
    // "A24_SPECIAL_EVENT_HUB_SCREEN".
    constexpr uintptr_t ACTIVATION_STAGES_VTABLE_RVAS[] = { 0x632a908, 0x632ad40, 0x62f7b40 };
    // "next_button" of the solo and the club panel. They share one handler.
    constexpr uintptr_t ACTIVATION_HUB_NEXT_BUTTONS[] = { 0x480, 0x4d8 };
    // void(hub): that handler. Opens the car list and waits for it.
    constexpr uintptr_t ACTIVATION_HUB_NEXT_CLICK_RVA = 0xcfc320;
    // Of the first hub; the second opens the daily events' list. START is the daily events' own.
    constexpr uintptr_t ACTIVATION_CAR_LIST_VTABLE_RVA = 0x6375588;
    // "next_button" of the three panels. They share one handler.
    constexpr uintptr_t EVENT_HUB_RACE_BUTTONS[] = { 0x418, 0x520, 0x5d0 };
    // void(hub): the RACE button's handler. Opens the car list and waits for it.
    constexpr uintptr_t EVENT_HUB_RACE_CLICK_RVA = 0xd1ad90;
    // void(hub), in the hubs of daily and special events: opens the ticket popup and waits for
    // it. What the popup answers is ignored.
    constexpr uintptr_t HUB_VT_REFILL_TICKETS   = 0x198;
    // "A24_TLE_ENERGY_REFILL_POPUP_v7". Has the fuel popup's free claim widget.
    constexpr uintptr_t EVENT_TICKET_POPUP_VTABLE_RVA  = 0x6454288;
    constexpr uintptr_t EVENT_TICKET_POPUP_CLAIM       = 0x3b8;
    // The token button refills every missing ticket at once.
    constexpr uintptr_t EVENT_TICKET_POPUP_TOKENS      = 0x388;
    constexpr uintptr_t EVENT_TICKET_TOKENS_CLICK_RVA  = 0x2309ea0;
    constexpr uintptr_t TICKET_POPUP_OWNER             = 0x2c8; // daily events or vault object
    constexpr uintptr_t EVENT_TICKET_POPUP_RULES       = 0x2d8;
    constexpr uintptr_t TICKET_RULES_VT_CAPACITY       = 0x90;  // void(rules, optional<int>* out)
    constexpr uintptr_t DAILY_EVENTS_VT_TICKET_SETTINGS = 0x30; // void(daily events, settings*** out)
    constexpr uintptr_t DAILY_EVENTS_VT_TICKETS        = 0xb8;  // void(daily events, int* out)
    constexpr uintptr_t TICKET_SETTINGS_VT_CAPACITY    = 0x20;  // void(settings, int* out)
    constexpr uintptr_t TICKET_SETTINGS_VT_PRICE       = 0x30;  // price per ticket*(settings)
    constexpr uintptr_t EVENT_CARD_GOAL         = 0x250;
    constexpr uintptr_t EVENT_GOAL_VT_CONDITIONS = 0x20; // vector of conditions*(goal)
    constexpr uintptr_t EVENT_GOAL_VT_LIMIT     = 0x28;  // optional<int>*(goal, out), flag at +4
    constexpr uintptr_t EVENT_GOAL_VT_CLAIMED   = 0x38;  // int(goal)
    constexpr uintptr_t DAILY_EVENT_VTABLE_RVA  = 0x63d2408;
    constexpr uintptr_t DAILY_EVENT_VT_COST     = 0x58;  // int*(event, out)
    // int64_t*(event, out): the player's best time in microseconds, 0 when there is none. Slot
    // 0x118 is a look-alike, it returns the time of the nitro ghost.
    constexpr uintptr_t DAILY_EVENT_VT_BEST_TIME = 0xf8;
    // From the object the event's virtual methods adjust to. Slot 0 returns a counted copy of it.
    constexpr uintptr_t DAILY_EVENT_ID_BACK     = 0x440;
    constexpr uintptr_t MODES_VT_DAILY_EVENTS   = 0x20;  // void(modes, out)
    constexpr uintptr_t DAILY_EVENTS_VTABLE_RVA = 0x62a4fc0;
    // Read by the "Not enough TLE Tickets to start TLE race" check (sub_14079df90).
    constexpr uintptr_t DAILY_EVENTS_TICKETS_BACK = 0xf8;
    // vector of special event pointers: events made of several races, "Activation" in the
    // game's names. Slot 0xa0 returns a filtered copy.
    constexpr uintptr_t DAILY_EVENTS_SPECIAL_BACK = 0x210;
    constexpr uintptr_t SPECIAL_EVENT_VTABLE_RVA  = 0x63d1958;
    constexpr uintptr_t SPECIAL_EVENT_VT_ID       = 0x18;  // void(event, string* out), counted
    constexpr uintptr_t SPECIAL_EVENT_VT_RUNNING  = 0x188; // bool()
    // vector of goal pointers, the "Collector Rewards". A claim names them by their index.
    constexpr uintptr_t SPECIAL_EVENT_GOALS       = 0x2a0;
    constexpr uintptr_t COLLECTOR_GOAL_VTABLE_RVA = 0x63f8e50;
    // bool(): reached and not claimed yet. Slot 0x18 tells whether it was claimed.
    constexpr uintptr_t COLLECTOR_GOAL_VT_CLAIMABLE = 0x20;
    constexpr uintptr_t SERVICES_VT_DAILY_EVENTS  = 0x58;  // void(services, out)
    // int64_t(service, string* event_id, vector<uint8_t>* goals, callback): releases the id and
    // copies the vector. Holds the string TimeLimitedSpecialEventClaimProgressionGoalReward.
    constexpr uintptr_t CLAIM_COLLECTOR_REWARDS_RVA = 0x1f484e0;
    constexpr uintptr_t DAILY_EVENTS_SERVICE_VT_CLAIM_GOALS = 0x60;
    // Same classes as in the career, so the CAR_LIST_* and CAR_SELECTION_* offsets hold.
    constexpr uintptr_t EVENT_CAR_LIST_VTABLE_RVA      = 0x6480668;
    constexpr uintptr_t EVENT_CAR_SELECTION_VTABLE_RVA = 0x63a5a28;

    // ---- Special events ----
    // The Showroom, "Vault" in the game's names. The service's slots after these skip
    // conditions, refill tickets, autoplay or cheat: never call those.
    // int64_t(service, const int32_t* event id, const int32_t* stage id, const int32_t* car id,
    // int, callback)
    constexpr uintptr_t VAULT_START_RACE_RVA  = 0x1f561c0;
    // Takes the same arguments as the career's.
    constexpr uintptr_t VAULT_FINISH_RACE_RVA = 0x1f55a70;
    // "A24_THE_VAULT_HUB_SCREEN_SOLO_v3", built by sub_141129490.
    constexpr uintptr_t VAULT_HUB_VTABLE_RVA  = 0x6357bd0;
    constexpr uintptr_t VAULT_HUB_STAGE       = 0x318;
    constexpr uintptr_t VAULT_HUB_NEXT_BUTTON = 0x380;
    constexpr uintptr_t VAULT_HUB_NEXT_ACTION = 0x388; // int32_t
    constexpr int32_t   VAULT_NEXT_CLAIMS_AUTOPLAY = 1;
    constexpr uintptr_t VAULT_HUB_CARDS       = 0x3e0; // vector of reward cards
    // void(hub): the NEXT button's handler. Opens the car list and waits for it.
    constexpr uintptr_t VAULT_HUB_NEXT_CLICK_RVA = 0x112ace0;
    // "A24_THE_VAULT_ENERGY_REFILL_POPUP_v6"
    constexpr uintptr_t VAULT_TICKET_POPUP_VTABLE_RVA = 0x6489108;
    constexpr uintptr_t VAULT_TICKET_POPUP_CLAIM      = 0x380;
    constexpr uintptr_t VAULT_TICKET_POPUP_TOKENS     = 0x350;
    constexpr uintptr_t VAULT_TICKET_TOKENS_CLICK_RVA = 0x2544c20;
    // These four write to an out pointer: int32_t*(stage, out).
    constexpr uintptr_t VAULT_STAGE_VT_ID         = 0x10;
    constexpr uintptr_t VAULT_STAGE_VT_COST       = 0x18;
    constexpr uintptr_t VAULT_STAGE_VT_CONDITIONS = 0x98;
    constexpr uintptr_t VAULT_STAGE_VT_MET        = 0xa0;
    constexpr uintptr_t VAULT_STAGE_VT_COMPLETED  = 0x110; // bool(stage)
    constexpr uintptr_t VAULT_CARD_GOAL           = 0x260;
    constexpr uintptr_t VAULT_GOAL_VT_CLAIMED     = 0x10; // int(goal)
    constexpr uintptr_t VAULT_GOAL_VT_LIMIT       = 0x28; // optional<int>*(goal, out), flag at +4
    // optional<vector of conditions*>*(goal, out), flag at +8
    constexpr uintptr_t VAULT_GOAL_VT_CONDITIONS  = 0x40;
    constexpr uintptr_t MODES_VT_VAULT            = 0x60; // void(modes, out)
    constexpr uintptr_t VAULT_VTABLE_RVA          = 0x62a8e08;
    // int32_t*(vault, out): what "Not enough Vault Tickets to start Vault race" compares.
    constexpr uintptr_t VAULT_VT_TICKET_CAPACITY  = 0x08;  // void(vault, int* out)
    constexpr uintptr_t VAULT_VT_TICKET_PRICE     = 0x98;  // void(vault, out): of one ticket
    constexpr uintptr_t VAULT_VT_TICKETS          = 0x70;
    // Same classes as in the career, so the CAR_LIST_* and CAR_SELECTION_* offsets hold.
    constexpr uintptr_t VAULT_CAR_LIST_VTABLE_RVA      = 0x64a2838;
    constexpr uintptr_t VAULT_CAR_SELECTION_VTABLE_RVA = 0x6741080;

    // ---- Race camera ----
    // void(view, const pose*): hands a view the camera pose of the frame: position,
    // rotation, FOV axis, FOV in radians. Every view class shares it.
    constexpr uintptr_t SET_CAMERA_POSE_RVA  = 0x650700;
    constexpr size_t    CAMERA_POSE_FOV      = 0x20;
    constexpr size_t    CAMERA_POSE_SIZE     = 0x24;
    // Set by the race view's constructor (sub_1408bf590).
    constexpr uintptr_t RACE_VIEW_VTABLE_RVA = 0x62b0860;

    // ---- Screens ----
    // path*(out, const char* path): every screen passes its layout's name through here.
    constexpr uintptr_t MAKE_LAYOUT_PATH_RVA = 0x2c07fe0;

    // ---- Reward screens ----
    // result*(rewards, result* out, int32_t group): opens "A24_REWARDS_SCREEN_items_and_boxes_v2"
    // for one of the three groups of new rewards and waits for it to close.
    constexpr uintptr_t SHOW_REWARDS_RVA = 0xeada80;
    constexpr uintptr_t NEW_REWARDS_CONTEXT      = 0x00;
    constexpr uintptr_t NEW_REWARDS_GROUPS       = 0x38;  // one vector of entries per group
    constexpr uintptr_t NEW_REWARDS_GROUP_STRIDE = 0x18;
    constexpr int32_t   NEW_REWARDS_GROUP_COUNT  = 3;
    // An entry. Its types are not the REWARD_* ones; sub_1422981f0 compares the two. Those with
    // two types are shown differently when the player already had enough.
    constexpr uintptr_t NEW_REWARD_STRIDE            = 0x98;
    constexpr uintptr_t NEW_REWARD_TYPE              = 0x90; // uint8_t
    constexpr uintptr_t NEW_REWARD_ID                = 0x00; // int32_t: the car, currency or pack
    constexpr uintptr_t NEW_REWARD_AMOUNT            = 0x04; // int32_t, not in packs
    constexpr uintptr_t NEW_REWARD_PARTS_AMOUNT      = 0x08; // int32_t, for import parts
    constexpr uint8_t   NEW_REWARD_CARD_PACK         = 0;
    constexpr uint8_t   NEW_REWARD_BLUEPRINTS        = 1;
    constexpr uint8_t   NEW_REWARD_BLUEPRINTS_FULL   = 4;
    constexpr uint8_t   NEW_REWARD_IMPORT_PARTS      = 6;
    constexpr uint8_t   NEW_REWARD_IMPORT_PARTS_FULL = 7;
    constexpr uint8_t   NEW_REWARD_CURRENCY          = 8;
    constexpr uint8_t   NEW_REWARD_WILDCARDS         = 19;
    constexpr uint8_t   NEW_REWARD_WILDCARDS_FULL    = 20;
    // What was inside a card pack: a vector of items. An item holds the same data as the entry
    // of its kind, but has its own type numbers (sub_142615360 picks by them).
    constexpr uintptr_t NEW_REWARD_PACK_ITEMS        = 0x08; // in a card pack entry
    constexpr uintptr_t PACK_ITEM_STRIDE             = 0x14;
    constexpr uintptr_t PACK_ITEM_TYPE               = 0x10; // uint8_t
    constexpr uint8_t   PACK_ITEM_BLUEPRINTS         = 0;
    constexpr uint8_t   PACK_ITEM_BLUEPRINTS_FULL    = 1;
    constexpr uint8_t   PACK_ITEM_WILDCARDS          = 2;
    constexpr uint8_t   PACK_ITEM_WILDCARDS_FULL     = 3;
    constexpr uint8_t   PACK_ITEM_IMPORT_PARTS       = 4;
    constexpr uint8_t   PACK_ITEM_IMPORT_PARTS_FULL  = 6;
    constexpr uint8_t   PACK_ITEM_CURRENCY           = 9;
    // What a screen leaves behind when it closes.
    constexpr uintptr_t SCREEN_RESULT_ANSWER      = 0x00;  // object*, null without an answer
    constexpr uintptr_t SCREEN_RESULT_ANSWER_FLAG = 0x08;  // bool, goes with the answer
    constexpr uintptr_t SCREEN_RESULT_CLOSED      = 0x10;  // bool
    constexpr uintptr_t SCREEN_RESULT_FAILED      = 0x190; // bool, an error object is at 0x18
    // int64_t(context, reward*): opens the "TRIUMPH REWARD UNLOCKED" screen and waits for
    // it to close. The reward starts with its uint16_t id. The screen's CLAIM button
    // (sub_142a6ba50) only closes it.
    constexpr uintptr_t SHOW_TRIUMPH_REWARD_RVA = 0x2816ab0;

    // ---- RacerState serialiser ----
    // Not called by the DLL, recorded because it is the source of truth for the
    // RS_* layout and the fastest way to re-derive it after a patch.
    // Located via its field-name strings; tools/decode_racer_state.py decodes it.
    //
    // Its caller is the "raw_observations" recorder (sub_144639a60): the state it
    // is handed is a COPY in a recording vector, not the live object. The hook
    // stays as a diagnostic, but resolve() must not write through its pointer.
    constexpr uintptr_t RACER_STATE_SERIALISER_RVA = 0x463a1d0;

    // ---- Credits and tokens ----
    // Wallet: one per currency, held by the object from the provider's slot 0xb8. The main
    // menu reads its token counter through that object's slot 0x90, which asks for currency 1.
    constexpr uintptr_t WALLET_VTABLE_RVA      = 0x6427040;
    constexpr uintptr_t PROVIDER_VT_WALLETS    = 0xb8;  // void**(provider, out)
    constexpr uintptr_t WALLETS_VT_GET         = 0x80;  // void(wallets, out, const int32_t* currency)
    constexpr uintptr_t WALLET_VT_BALANCE      = 0x18;  // int32_t*(wallet, out)
    constexpr uintptr_t WALLET_GET_BALANCE_RVA = 0x684b10;
    constexpr uintptr_t WALLET_CURRENCY        = 0x38;  // int32_t: 0 credits, 1 tokens
    constexpr int32_t   CURRENCY_CREDITS       = 0;
    constexpr int32_t   CURRENCY_TOKENS        = 1;
    constexpr int32_t   CURRENCY_STYLE_TOKENS  = 14;

    // ---- Multiplayer race messages ----
    constexpr uintptr_t READ_RACER_RVA            = 0x44b5cb0; // bool(stream, racer)
    constexpr uintptr_t RACER_MESSAGE_CAR         = 0x00;      // uint32_t, car id
    constexpr uintptr_t RACER_MESSAGE_RANK        = 0x04;      // uint16_t, looks like the car rank
    // The same for a player in every session, whatever the car.
    constexpr uintptr_t RACER_MESSAGE_ACCOUNT      = 0x06;
    constexpr size_t    RACER_MESSAGE_ACCOUNT_SIZE = 16;
    constexpr uintptr_t RACER_MESSAGE_NAME        = 0x18;      // string*, at most 64 characters
    // id*(id* out, string* name): makes the 16 bytes above, a hash. When a race starts, the game
    // calls it for each player the server announced, to find which racer is which.
    constexpr uintptr_t HASH_RACER_ACCOUNT_RVA    = 0x44a99d0;
    constexpr uintptr_t MATCH_RACER_RETURN_RVA    = 0x16aa770;
    // The hashed name sits in the announced player, which starts with the federation ID.
    constexpr uintptr_t ANNOUNCED_PLAYER_NAME     = 0x10;
    constexpr uintptr_t ANNOUNCED_PLAYER_USER     = 0x00;      // string*
    constexpr uintptr_t ANNOUNCED_PLAYER_HAS_USER = 0x08;      // bool

    // ---- Multiplayer rank ----
    // The series event's interface, set by its constructor (sub_141bedd20). It keeps the current
    // league and division as indices. The slots next to these return a second pair, left alone.
    constexpr uintptr_t SERIES_VTABLE_RVA       = 0x63f9aa8;
    constexpr uintptr_t SERIES_LEAGUES          = 0xa0; // vector of league pointers, Bronze first
    constexpr uintptr_t SERIES_VT_LEAGUE        = 0x30; // void**(event, out)
    constexpr uintptr_t SERIES_VT_DIVISION      = 0x40; // void**(event, out)
    constexpr uintptr_t SERIES_VT_INDICES       = 0x50; // out*(event, out): league, division, present
    // void**(event, out, car): the lowest division that allows the car.
    constexpr uintptr_t SERIES_VT_CAR_DIVISION   = 0x68;
    constexpr uintptr_t SERIES_VT_FIRST_DIVISION = 0xc0; // void**(event, out): while unranked
    constexpr uintptr_t DIVISION_VT_RANK         = 0x08; // {league, division}*(division, out)
    constexpr uintptr_t SERIES_GET_LEAGUE_RVA   = 0x1bf2590;
    constexpr uintptr_t SERIES_GET_DIVISION_RVA = 0x1bf24b0;
    constexpr uintptr_t SERIES_GET_INDICES_RVA  = 0x1bf25f0;
    constexpr uintptr_t LEAGUE_VT_DIVISIONS     = 0x40; // divisions*(league)
    constexpr uintptr_t LEAGUE_VT_DIVISION      = 0x48; // void**(league, out, int): null past the end
    constexpr uintptr_t DIVISIONS_VT_COUNT      = 0x50; // size_t(divisions)

    // ---- Star up ----
    // The object with the wallets is the garage: it also holds every car, owned or not.
    constexpr uintptr_t GARAGE_VTABLE_RVA      = 0x63f2ec8;
    constexpr uintptr_t GARAGE_CARS            = 0x238; // vector of car pointers
    constexpr uintptr_t SERVICES_VT_CARS       = 0x20;  // void(services, out)
    constexpr uintptr_t CAR_SERVICE_VT_STAR_UP = 0x20;
    // int64_t(service, const int32_t* car id, const uint8_t* tier, callback): "UnlockUpgradeTier",
    // sent by the garage's STAR UP button (sub_142516f30).
    constexpr uintptr_t STAR_UP_RVA            = 0x1f50100;
    // int64_t(service, const int32_t* car id, uint8_t stat, const uint8_t* current stage,
    // callback): "UpgradeCarStatLevel", sent by the UPGRADE button (sub_142516000). It spends
    // credits: check the price first.
    constexpr uintptr_t UPGRADE_STAT_RVA            = 0x1f50ae0;
    constexpr uintptr_t CAR_SERVICE_VT_UPGRADE_STAT = 0x28;
    // int64_t(service, const int32_t* car id, uint8_t stat, const uint8_t* tier, const int32_t*
    // part id, bool wildcard, callback): "InstallUpgradeItem", sent by the APPLY button through the
    // garage (sub_141af4160). The next slot sends the same name for another purpose: not understood.
    constexpr uintptr_t APPLY_PART_RVA              = 0x1ef5ea0;
    constexpr uintptr_t CAR_SERVICE_VT_APPLY_PART   = 0x38;
    // int64_t(service, const int32_t* car id, callback): "BuyCar", sent by the garage's UNLOCK CAR
    // button (sub_142500120). Only send it for a car with a blueprint price.
    constexpr uintptr_t BUY_CAR_RVA            = 0x1ebefe0;
    constexpr uintptr_t CAR_SERVICE_VT_BUY     = 0x10;
    // int64_t(service, const int32_t* car id, callback): "UnlockAssemblyStage", sent by the
    // ASSEMBLE button (sub_142610dc0).
    constexpr uintptr_t ASSEMBLE_PART_RVA       = 0x1f4fde0;
    constexpr uintptr_t CAR_SERVICE_VT_ASSEMBLE = 0x18;
    // result*(rewards, result* out): what follows new rewards. Opens the "You have enough
    // blueprints" popup for the cars it lists, and nothing when the list stays empty.
    constexpr uintptr_t SHOW_CAR_NEWS_RVA      = 0xeab8b0;
    constexpr uintptr_t CAR_NEWS_NEW_CARS      = 0x90;  // vector<int32_t> of car ids
    constexpr uintptr_t CAR_NEWS_STAR_UPS      = 0xa8;  // vector<int32_t> of car ids
    constexpr uintptr_t CAR_NEWS_PARTS         = 0xc0;  // vector<int32_t> of car ids
    // void*(context, list*, const vector<int32_t>* car ids, int kind): adds the cars of one reward.
    constexpr uintptr_t ADD_CAR_NEWS_RVA       = 0xeaa0b0;
    constexpr int32_t   CAR_NEWS_KIND_NEW_CAR  = 0;
    constexpr int32_t   CAR_NEWS_KIND_STAR_UP  = 1;
    constexpr int32_t   CAR_NEWS_KIND_PART     = 2;

    // ---- Server requests ----
    // int64_t*(service, request**): every request to the server is queued here.
    constexpr uintptr_t QUEUE_REQUEST_RVA      = 0x1ee1680;
    constexpr uintptr_t REQUEST_NAME           = 0x18;  // game string

    // ---- Player profile ----
    // A screen's router opens other screens over it. Some screens have it at a fixed place, the
    // others in a virtual base. A getter in its vtable reads the screen's context.
    constexpr uintptr_t ROUTER_VT_CONTEXT          = 0x28;
    constexpr uintptr_t SCREEN_ROUTER              = 0x2a0;
    constexpr uintptr_t ROUTER_CONTEXT_RVA         = 0x54cef0;
    constexpr uintptr_t SCREEN_BASES               = 0x08;
    constexpr uintptr_t SCREEN_BASES_ROUTER        = 0x20; // int32_t, from SCREEN_BASES
    constexpr uintptr_t BASE_ROUTER_CONTEXT_RVA    = 0x6904e0; // behind an adjusting jump
    constexpr uintptr_t CONTEXT_USERS              = 0x148; // null without a session
    constexpr uintptr_t USERS_VTABLE_RVA           = 0x6250798;
    // user**(users, user** out, const credential*): adds the user when unknown, and keeps it.
    constexpr uintptr_t USERS_VT_GET               = 0x18;
    constexpr int32_t   CREDENTIAL_FEDERATION      = 1;
    // void*(router, result* out, user**, const int32_t* origin): returns once it is closed.
    constexpr uintptr_t OPEN_PROFILE_RVA           = 0xc05ed0;
    constexpr int32_t   PROFILE_ORIGIN_LEADERBOARD = 0;
    constexpr uintptr_t DESTROY_PROFILE_RESULT_RVA = 0x540f20; // void(result*)
    constexpr size_t    PROFILE_RESULT_SIZE        = 0x180;

    // ---- Reconnect ----
    // void(menus, reason): closes every screen. The game then starts over from the splash screen
    // and connects again, which is what Retry on a connection error does.
    constexpr uintptr_t END_SESSION_RVA        = 0xa291b0;
    constexpr int32_t   END_SESSION_RESTART    = 2;  // 1 quits the game
    // The object that runs the menus: *(app + APP_GAME) + GAME_MENUS.
    constexpr uintptr_t APP_POINTER_RVA        = 0x6da1250;
    constexpr uintptr_t APP_GAME               = 0x178;
    constexpr uintptr_t GAME_MENUS             = 0xed8;
    constexpr uintptr_t MENUS_VTABLE_RVA       = 0x62c31d8;
    constexpr uintptr_t MENUS_ENDING           = 0x120;  // bool
    constexpr uintptr_t MENUS_PHASE            = 0x3ac;  // int32_t: 1 ending, 2 loading, 3 race
    constexpr int32_t   MENUS_PHASE_MENU       = 0;

    // ---- Replay ----
    // void*(clock, const int64_t* delta): moves the replay's time on, in microseconds.
    constexpr uintptr_t REPLAY_CLOCK_UPDATE_RVA = 0x484ddc0;
    constexpr uintptr_t REPLAY_CLOCK_PLAYING    = 0x28;
    constexpr uintptr_t REPLAY_CLOCK_RECORDING  = 0x60;
    constexpr uintptr_t REPLAY_CLOCK_TIME       = 0x88;
    // The part of the clock the race uses. Stop and start are queued until the next update.
    constexpr uintptr_t REPLAY_CLOCK_CONTROLS   = 0xc8;
    constexpr uintptr_t REPLAY_VT_START         = 0x00;
    constexpr uintptr_t REPLAY_VT_STOP          = 0x08;
    constexpr uintptr_t REPLAY_VT_SET_TIME      = 0x58;  // void(controls, const int64_t* time)
    constexpr uintptr_t RECORDING_VT_DURATION   = 0x40;  // int64_t*(recording, int64_t* out)

    // ---- Device ID ----
    // The app object, and the way from it to the encrypted store kept in Windows' Credential
    // Manager (sub_14509ecd0 builds the last two).
    constexpr uintptr_t APP_RVA                 = 0x6da1250;
    constexpr uintptr_t APP_VTABLE_RVA          = 0x62398f8;
    constexpr uintptr_t APP_ONLINE              = 0x600;
    constexpr uintptr_t ONLINE_VTABLE_RVA       = 0x63bd018;
    constexpr uintptr_t ONLINE_PLATFORM         = 0x28;
    constexpr uintptr_t PLATFORM_VTABLE_RVA     = 0x666e668;
    constexpr uintptr_t PLATFORM_STORE          = 0x38;
    constexpr uintptr_t SECURE_STORE_VTABLE_RVA = 0x666edb8;
    // result*(store, result*, const std::string* key): deletes one key and saves the rest.
    constexpr uintptr_t SECURE_STORE_REMOVE_RVA = 0x50af320;
    // std::string "OLU_HDIDFV". Without that key sub_1450a2230 makes a random UUID and saves it.
    constexpr uintptr_t DEVICE_ID_KEY_RVA       = 0x6e0cc50;

    // ---- Analytics ----
    // result*(connection, result*, events*): sends "SendClientTrackingEvents". The events are a
    // vector of object pointers.
    constexpr uintptr_t SEND_ANALYTICS_RVA        = 0x4065210;
    constexpr uintptr_t FREE_ANALYTICS_EVENTS_RVA = 0x2beaf0; // void(events*): leaves the vector empty

    // ---- Texts ----
    // void*(texts, out, description): every translated text on screen passes through it.
    constexpr uintptr_t FORMAT_TEXT_RVA        = 0x2bfb780;
    constexpr uintptr_t TEXTS_VTABLE_RVA       = 0x6517908;
    constexpr uintptr_t TEXTS_VT_FIND          = 0x98;  // entry*(texts, const int32_t* text id)
    constexpr uintptr_t TEXT_ENTRY_STRING      = 0x18;
    constexpr uintptr_t STRING_CHARS           = 0x18; // zero-terminated, in every game string
    // int32_t*(out, const int32_t* id): the text ids of STR_CAR_<id> and STR_BRAND_<id>.
    constexpr uintptr_t CAR_NAME_TEXT_ID_RVA   = 0xb2d870;
    constexpr uintptr_t BRAND_NAME_TEXT_ID_RVA = 0xb2d9b0;

    // ---- Garage level ----
    // uint16_t*(profile, uint16_t* out): reads the word at profile+0x298. The profile
    // parser (sub_143ce60d0) stores "garageLevel" at stats+0x8, and stats is profile+0x290.
    constexpr uintptr_t GET_GARAGE_LEVEL_RVA = 0x37ddc90;

    // ---- Per-racer local-player detection ----
    // Meaning unknown. 1 for AI cars; 2, 3 and 4 were all seen for the player on one build, and
    // it changes from race to race, so never compare it with one of those.
    constexpr uintptr_t PA_MARK    = 0x20;
    constexpr uint32_t  PA_MARK_AI = 1;

} // namespace offsets
