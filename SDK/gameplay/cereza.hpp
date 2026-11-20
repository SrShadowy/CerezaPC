#pragma once
#include <cstdint>
#include "../core/types.hpp"
#include "../core/memory.hpp"

namespace cereza::player {

enum class CerezaState : u32 {
    IDLE = 0,
    WALKING,
    RUNNING,
    CLIMBING,
    CASTING_MAGIC,
    HOLDING_CHESHIRE,
    FALLING,
    HURT
};

struct CerezaEntity {
    Vec3 position{};
    Quat rotation{};
    Vec3 velocity{};
    f32 health{100.0f};
    f32 max_health{100.0f};
    f32 magic_gauge{100.0f};
    CerezaState state{CerezaState::IDLE};
    u32 flags{0};
};

inline constexpr u64 CEREZA_CONTROLLER_STR_OFFSET = 0x19bb832ULL;
inline constexpr u64 CEREZA_INIT_FN_OFFSET        = 0xad2894ULL;

[[nodiscard]] inline bool is_holding_cheshire(const CerezaEntity& e) noexcept {
    return e.state == CerezaState::HOLDING_CHESHIRE;
}

} // namespace cereza::player
