#pragma once

#include <cmath>
#include <cstdint>

namespace math {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

// Matches Unity 6 TransformHierarchy 48-byte TRS layout.
struct TRS {
    Vec3 pos;
    float pad0 = 0.0f;
    Quat rot;
    Vec3 scale;
    float pad1 = 0.0f;
};
static_assert(sizeof(TRS) == 48, "Unity TransformHierarchy TRS struct must be 48 bytes");

inline bool IsFinite(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float Distance(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline Quat QuatMul(const Quat& a, const Quat& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

inline Vec3 QuatRotate(const Quat& q, const Vec3& v) {
    const float tx = 2.0f * (q.y * v.z - q.z * v.y);
    const float ty = 2.0f * (q.z * v.x - q.x * v.z);
    const float tz = 2.0f * (q.x * v.y - q.y * v.x);

    const float cx = q.y * tz - q.z * ty;
    const float cy = q.z * tx - q.x * tz;
    const float cz = q.x * ty - q.y * tx;

    return {
        v.x + q.w * tx + cx,
        v.y + q.w * ty + cy,
        v.z + q.w * tz + cz
    };
}

/**
 * Projects a 3D world coordinate into 2D screen pixel coordinates using
 * Unity's column-major 4x4 View-Projection matrix (nativeCam + 0x0F8).
 */
inline bool WorldToScreen(const Vec3& world, const float vp[16], float screenW, float screenH, Vec2& outScreen, float& outClipW) {
    const float clipX = world.x * vp[0] + world.y * vp[4] + world.z * vp[8]  + vp[12];
    const float clipY = world.x * vp[1] + world.y * vp[5] + world.z * vp[9]  + vp[13];
    const float clipW = world.x * vp[3] + world.y * vp[7] + world.z * vp[11] + vp[15];
    outClipW = clipW;

    if (!std::isfinite(clipX) || !std::isfinite(clipY) || !std::isfinite(clipW)) {
        return false;
    }
    if (clipW <= 0.1f) {
        return false;
    }

    const float invW = 1.0f / clipW;
    const float ndcX = clipX * invW;
    const float ndcY = clipY * invW;

    outScreen.x = (ndcX + 1.0f) * 0.5f * screenW;
    outScreen.y = (1.0f - ndcY) * 0.5f * screenH;
    return true;
}

} // namespace math
