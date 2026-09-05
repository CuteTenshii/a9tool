#pragma once

struct Vec2 { float x, y; };
struct Vec3 { float x, y, z; };

namespace math {

    // Projects a world-space point onto the screen.
    //
    // Expects a row-major view-projection matrix (DirectX/HLSL convention):
    //   clip = worldPos * VP   where worldPos is a row vector
    // The matrix is stored as float[16] in row-major order: m[row*4 + col].
    //
    // If your game uses a column-major matrix (OpenGL style), transpose it first.
    // Returns false if the point is behind the camera (w <= 0) or off-screen.
    // depth_out receives clip-space w, which for a standard perspective VP is the
    // distance from the camera along the view axis.
    bool world_to_screen(const Vec3& world,
                         const float* vp_matrix,
                         int viewport_w, int viewport_h,
                         Vec2& screen_out,
                         float* depth_out = nullptr);

    float distance(const Vec3& a, const Vec3& b);

} // namespace math
