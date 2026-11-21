#pragma once
#include <cstdint>
#include "../core/types.hpp"

namespace cereza {

struct CameraParameters {
    Vec3 target_position{};
    Vec3 eye_position{};
    f32 pitch{35.0f};  // Ângulo de elevação isométrico (graus)
    f32 yaw{45.0f};    // Rotação em torno do cenário (graus)
    f32 distance{12.0f};
    f32 fov{45.0f};
    f32 aspect_ratio{16.0f / 9.0f};
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] Vec3 camera_calculate_eye_position(const CameraParameters& cam) noexcept;
void camera_update_eye(CameraParameters& cam) noexcept;
void camera_set_target(CameraParameters& cam, const Vec3& new_target) noexcept;
void camera_set_distance(CameraParameters& cam, f32 distance) noexcept;

} // namespace sdk
} // namespace cereza
