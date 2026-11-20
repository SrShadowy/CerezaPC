#pragma once
#include <cstdint>
#include "../core/types.hpp"

namespace cereza::input {

struct JoyConLeftState {
    Vec2 stick{};
    bool btn_l{false};
    bool btn_zl{false};
    bool dpad_up{false};
    bool dpad_down{false};
    bool dpad_left{false};
    bool dpad_right{false};
    bool btn_minus{false};
};

struct JoyConRightState {
    Vec2 stick{};
    bool btn_r{false};
    bool btn_zr{false};
    bool btn_a{false};
    bool btn_b{false};
    bool btn_x{false};
    bool btn_y{false};
    bool btn_plus{false};
};

struct BimanualInputState {
    JoyConLeftState  cereza{};
    JoyConRightState cheshire{};
    bool is_gamepad{true};
};

[[nodiscard]] inline bool has_cereza_movement(const BimanualInputState& in) noexcept {
    constexpr f32 DEADZONE = 0.15f;
    return (in.cereza.stick.x * in.cereza.stick.x + in.cereza.stick.y * in.cereza.stick.y) > (DEADZONE * DEADZONE);
}

[[nodiscard]] inline bool has_cheshire_movement(const BimanualInputState& in) noexcept {
    constexpr f32 DEADZONE = 0.15f;
    return (in.cheshire.stick.x * in.cheshire.stick.x + in.cheshire.stick.y * in.cheshire.stick.y) > (DEADZONE * DEADZONE);
}

} // namespace cereza::input
