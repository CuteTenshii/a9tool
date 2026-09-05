#include "math.h"
#include <cmath>

bool math::world_to_screen(const Vec3& world,
                            const float* m,
                            int vw, int vh,
                            Vec2& out,
                            float* depth_out) {
    // Row-major VP: clip = worldPos * M
    float clipX = m[0]*world.x + m[4]*world.y + m[8] *world.z + m[12];
    float clipY = m[1]*world.x + m[5]*world.y + m[9] *world.z + m[13];
    float clipW = m[3]*world.x + m[7]*world.y + m[11]*world.z + m[15];

    if (depth_out) *depth_out = clipW;
    if (clipW <= 0.001f) return false;

    float ndcX = clipX / clipW;
    float ndcY = clipY / clipW;

    out.x = (1.0f + ndcX) * vw * 0.5f;
    out.y = (1.0f - ndcY) * vh * 0.5f;

    return out.x >= 0.f && out.x <= vw && out.y >= 0.f && out.y <= vh;
}

float math::distance(const Vec3& a, const Vec3& b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx*dx + dy*dy + dz*dz);
}
