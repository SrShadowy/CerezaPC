#include "../../SDK/gameplay/input.hpp"
#include <cmath>

namespace cereza::sdk {

bool input_has_cereza_movement(const BimanualInputState& in, f32 deadzone) noexcept {
    const f32 dz_sq = deadzone * deadzone;
    return (in.cereza.stick.x * in.cereza.stick.x + in.cereza.stick.y * in.cereza.stick.y) > dz_sq;
}

bool input_has_cheshire_movement(const BimanualInputState& in, f32 deadzone) noexcept {
    const f32 dz_sq = deadzone * deadzone;
    return (in.cheshire.stick.x * in.cheshire.stick.x + in.cheshire.stick.y * in.cheshire.stick.y) > dz_sq;
}

Vec2 input_apply_stick_deadzone(const Vec2& raw_stick, f32 deadzone) noexcept {
    const f32 mag = vec2_length(raw_stick);
    if (mag <= deadzone) {
        return Vec2{0.0f, 0.0f};
    }
    // Reescalar linearmente de 0 a 1 fora da deadzone
    const f32 normalized_mag = (mag - deadzone) / (1.0f - deadzone);
    const f32 scale = normalized_mag / mag;
    return Vec2{raw_stick.x * scale, raw_stick.y * scale};
}

void input_reset_state(BimanualInputState& in) noexcept {
    in.cereza = JoyConLeftState{};
    in.cheshire = JoyConRightState{};
}

} // namespace cereza::sdk
