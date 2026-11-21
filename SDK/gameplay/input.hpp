#pragma once
#include <cstdint>
#include "../core/types.hpp"

namespace cereza {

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

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] bool input_has_cereza_movement(const BimanualInputState& in, f32 deadzone = 0.15f) noexcept;
[[nodiscard]] bool input_has_cheshire_movement(const BimanualInputState& in, f32 deadzone = 0.15f) noexcept;
[[nodiscard]] Vec2 input_apply_stick_deadzone(const Vec2& raw_stick, f32 deadzone = 0.15f) noexcept;
void input_reset_state(BimanualInputState& in) noexcept;

} // namespace sdk
} // namespace cereza
