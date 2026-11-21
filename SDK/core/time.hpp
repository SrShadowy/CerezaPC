#pragma once
#include <cstdint>
#include "types.hpp"

namespace cereza {

enum class DrawFrameRateType : u32 {
    FPS_30  = 0,
    FPS_60  = 1,
    FPS_120 = 2,
    DYNAMIC = 3
};

enum class MotionFrameRateType : u32 {
    FIXED_30 = 0,
    FIXED_60 = 1,
    MEASURED = 2
};

struct TimeState {
    f32 delta_time{1.0f / 60.0f};
    f32 time_scale{1.0f};
    f32 unscaled_delta{1.0f / 60.0f};
    u64 frame_count{0};
    DrawFrameRateType draw_rate{DrawFrameRateType::FPS_60};
    MotionFrameRateType motion_rate{MotionFrameRateType::MEASURED};
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] f32 get_target_fps(DrawFrameRateType type) noexcept;
[[nodiscard]] f32 compute_delta_time(DrawFrameRateType type, f32 scale = 1.0f) noexcept;
void step_time(TimeState& state, f32 measured_dt) noexcept;
void set_target_draw_rate(TimeState& state, DrawFrameRateType rate) noexcept;
[[nodiscard]] bool is_variable_rate(DrawFrameRateType type) noexcept;

} // namespace sdk
} // namespace cereza
