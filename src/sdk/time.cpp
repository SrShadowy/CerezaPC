#include "../../SDK/core/time.hpp"
#include "offsets.hpp"

namespace cereza::sdk {

f32 get_target_fps(DrawFrameRateType type) noexcept {
    switch (type) {
        case DrawFrameRateType::FPS_30:  return 30.0f;
        case DrawFrameRateType::FPS_60:  return 60.0f;
        case DrawFrameRateType::FPS_120: return 120.0f;
        case DrawFrameRateType::DYNAMIC: return 0.0f;
    }
    return 60.0f;
}

f32 compute_delta_time(DrawFrameRateType type, f32 scale) noexcept {
    const f32 target = get_target_fps(type);
    if (target > 0.0f) {
        return (1.0f / target) * scale;
    }
    return (1.0f / 60.0f) * scale;
}

void step_time(TimeState& state, f32 measured_dt) noexcept {
    state.frame_count++;
    state.unscaled_delta = measured_dt;

    if (state.motion_rate == MotionFrameRateType::FIXED_60) {
        state.delta_time = (1.0f / 60.0f) * state.time_scale;
    } else if (state.motion_rate == MotionFrameRateType::FIXED_30) {
        state.delta_time = (1.0f / 30.0f) * state.time_scale;
    } else {
        state.delta_time = measured_dt * state.time_scale;
    }
}

void set_target_draw_rate(TimeState& state, DrawFrameRateType rate) noexcept {
    state.draw_rate = rate;
}

bool is_variable_rate(DrawFrameRateType type) noexcept {
    return type == DrawFrameRateType::DYNAMIC;
}

} // namespace cereza::sdk
