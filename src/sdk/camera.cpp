#include "../../SDK/gameplay/camera.hpp"
#include "offsets.hpp"
#include <cmath>

namespace cereza::sdk {

Vec3 camera_calculate_eye_position(const CameraParameters& cam) noexcept {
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

void camera_update_eye(CameraParameters& cam) noexcept {
    cam.eye_position = camera_calculate_eye_position(cam);
}

void camera_set_target(CameraParameters& cam, const Vec3& new_target) noexcept {
    cam.target_position = new_target;
    camera_update_eye(cam);
}

void camera_set_distance(CameraParameters& cam, f32 distance) noexcept {
    cam.distance = distance;
    camera_update_eye(cam);
}

} // namespace cereza::sdk
