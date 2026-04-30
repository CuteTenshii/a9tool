#pragma once
#include <cstdint>

// Fill these in after scanning / reversing your game binary.
// Pattern examples are given as IDA-style byte strings — replace with real ones.
namespace offsets {

    // ---- World / session ----
    // Pointer to the world/session object; follow with PLAYER_LIST offset
    constexpr uintptr_t WORLD_PTR      = 0x0; // TODO: pattern scan → ptr
    constexpr uintptr_t PLAYER_LIST    = 0x0; // TODO: offset from world object to player array
    constexpr uintptr_t PLAYER_COUNT   = 0x0; // TODO: offset from world object to player count (int)
    constexpr uintptr_t LOCAL_PLAYER   = 0x0; // TODO: offset from world object to local player ptr

    // ---- Per-player object ----
    constexpr uintptr_t PLAYER_POS     = 0x0; // TODO: vec3 (3 floats, xyz)
    constexpr uintptr_t PLAYER_NAME    = 0x0; // TODO: char[64] or char*
    constexpr uintptr_t PLAYER_TEAM    = 0x0; // TODO: int
    constexpr uintptr_t PLAYER_HEALTH  = 0x0; // TODO: float or int

    // ---- Car / physics ----
    // offset from the player object to its car's speed float
    constexpr uintptr_t CAR_SPEED      = 0x0; // TODO: float (current speed)
    constexpr uintptr_t CAR_MAX_SPEED  = 0x0; // TODO: float (cap enforced client-side)

    // ---- Camera ----
    // View-projection matrix: float[16], row-major (DirectX convention)
    constexpr uintptr_t VIEW_PROJ_MTX  = 0x0; // TODO: absolute address or offset from cam object

} // namespace offsets
