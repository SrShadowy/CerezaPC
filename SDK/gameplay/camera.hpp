#pragma once
#include <cstdint>
#include "../core/types.hpp"
#include "../core/memory.hpp"

namespace cereza::camera {

struct CameraParameters {
    Vec3 target_position{};
    Vec3 eye_position{};
    f32 pitch{35.0f};  // Ângulo de elevação isométrico padrão
    f32 yaw{45.0f};    // Rotação em torno do cenário
    f32 distance{12.0f};
    f32 fov{45.0f};
    f32 aspect_ratio{16.0f / 9.0f};
};

inline constexpr u64 CAMERA_OFFSET_STR_OFFSET = 0x19c0418ULL;
inline constexpr u64 CAMERA_CONFIG_FN_OFFSET_1 = 0x1afcd0ULL;
inline constexpr u64 CAMERA_CONFIG_FN_OFFSET_2 = 0x240944ULL;

[[nodiscard]] inline Vec3 calculate_eye_position(const CameraParameters& cam) noexcept {
    constexpr f32 DEG_TO_RAD = 3.14159265f / 180.0f;
    const f32 p = cam.pitch * DEG_TO_RAD;
    const f32 y = cam.yaw * DEG_TO_RAD;

    return Vec3{
        cam.target_position.x + cam.distance * std::cos(p) * std::sin(y),
        cam.target_position.y + cam.distance * std::sin(p),
        cam.target_position.z + cam.distance * std::cos(p) * std::cos(y),
        0.0f
    };
}

} // namespace cereza::camera
