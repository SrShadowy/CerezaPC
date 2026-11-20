#pragma once
#include <cstdint>
#include <cmath>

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

struct alignas(8) Vec2 {
    f32 x{0.0f};
    f32 y{0.0f};
};

struct alignas(16) Vec3 {
    f32 x{0.0f};
    f32 y{0.0f};
    f32 z{0.0f};
    f32 _pad{0.0f};

    [[nodiscard]] f32 length_sq() const noexcept {
        return x * x + y * y + z * z;
    }

    [[nodiscard]] f32 length() const noexcept {
        return std::sqrt(length_sq());
    }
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

} // namespace cereza
