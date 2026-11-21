#include "../../SDK/core/types.hpp"
#include <cmath>

namespace cereza::sdk {

f32 vec2_length_sq(const Vec2& v) noexcept {
    return v.x * v.x + v.y * v.y;
}

f32 vec2_length(const Vec2& v) noexcept {
    return std::sqrt(vec2_length_sq(v));
}

Vec2 vec2_normalize(const Vec2& v) noexcept {
    const f32 len = vec2_length(v);
    if (len <= 0.000001f) {
        return Vec2{0.0f, 0.0f};
    }
    const f32 inv = 1.0f / len;
    return Vec2{v.x * inv, v.y * inv};
}

f32 vec3_length_sq(const Vec3& v) noexcept {
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

f32 vec3_length(const Vec3& v) noexcept {
    return std::sqrt(vec3_length_sq(v));
}

Vec3 vec3_normalize(const Vec3& v) noexcept {
    const f32 len = vec3_length(v);
    if (len <= 0.000001f) {
        return Vec3{0.0f, 0.0f, 0.0f, 0.0f};
    }
    const f32 inv = 1.0f / len;
    return Vec3{v.x * inv, v.y * inv, v.z * inv, 0.0f};
}

f32 vec3_dot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 vec3_cross(const Vec3& a, const Vec3& b) noexcept {
    return Vec3{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
        0.0f
    };
}

f32 vec4_length_sq(const Vec4& v) noexcept {
    return v.x * v.x + v.y * v.y + v.z * v.z + v.w * v.w;
}

f32 vec4_length(const Vec4& v) noexcept {
    return std::sqrt(vec4_length_sq(v));
}

Quat quat_identity() noexcept {
    return Quat{0.0f, 0.0f, 0.0f, 1.0f};
}

Mat4 mat4_identity() noexcept {
    Mat4 res{};
    res.m[0][0] = 1.0f;
    res.m[1][1] = 1.0f;
    res.m[2][2] = 1.0f;
    res.m[3][3] = 1.0f;
    return res;
}

Mat4 mat4_multiply(const Mat4& a, const Mat4& b) noexcept {
    Mat4 res{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            f32 sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[r][k] * b.m[k][c];
            }
            res.m[r][c] = sum;
        }
    }
    return res;
}

} // namespace cereza::sdk
