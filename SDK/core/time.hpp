#pragma once
#include <cstdint>
#include "types.hpp"
#include "memory.hpp"

namespace cereza::time {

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

inline constexpr u64 DRAW_FPS_TYPE_STR_OFFSET = 0x19d5572ULL;
inline constexpr u64 FPS_CONFIG_FN_OFFSET     = 0x13f3810ULL;

[[nodiscard]] inline f32 get_target_fps(DrawFrameRateType type) noexcept {
    switch (type) {
        case DrawFrameRateType::FPS_30:  return 30.0f;
        case DrawFrameRateType::FPS_60:  return 60.0f;
        case DrawFrameRateType::FPS_120: return 120.0f;
        case DrawFrameRateType::DYNAMIC: return 0.0f;
    }
    return 60.0f;
}

} // namespace cereza::time
