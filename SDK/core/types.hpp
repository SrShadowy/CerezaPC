#pragma once
#include <cstdint>

namespace cereza {

using u8  = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

using i8  = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

using f32 = float;
using f64 = double;

// Structs POD puras com alinhamento SIMD garantido
struct alignas(8) Vec2 {
    f32 x{0.0f};
    f32 y{0.0f};
};

struct alignas(16) Vec3 {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 z{0.0f};
    f32 _pad{0.0f};
};

struct alignas(16) Vec4 {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 z{0.0f};
    f32 w{0.0f};
};

struct alignas(16) Quat {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 z{0.0f};
    f32 w{1.0f};
};

struct alignas(16) Mat4 {
    f32 m[4][4]{};
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] f32 vec2_length_sq(const Vec2& v) noexcept;
[[nodiscard]] f32 vec2_length(const Vec2& v) noexcept;
[[nodiscard]] Vec2 vec2_normalize(const Vec2& v) noexcept;

[[nodiscard]] f32 vec3_length_sq(const Vec3& v) noexcept;
[[nodiscard]] f32 vec3_length(const Vec3& v) noexcept;
[[nodiscard]] Vec3 vec3_normalize(const Vec3& v) noexcept;
[[nodiscard]] f32 vec3_dot(const Vec3& a, const Vec3& b) noexcept;
[[nodiscard]] Vec3 vec3_cross(const Vec3& a, const Vec3& b) noexcept;

[[nodiscard]] f32 vec4_length_sq(const Vec4& v) noexcept;
[[nodiscard]] f32 vec4_length(const Vec4& v) noexcept;

[[nodiscard]] Quat quat_identity() noexcept;
[[nodiscard]] Mat4 mat4_identity() noexcept;
[[nodiscard]] Mat4 mat4_multiply(const Mat4& a, const Mat4& b) noexcept;

} // namespace sdk
} // namespace cereza
