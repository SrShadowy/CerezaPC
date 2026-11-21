#pragma once
#include <cstdint>
#include "../core/types.hpp"

namespace cereza {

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

struct alignas(16) CerezaEntity {
    Vec3 position{};
    Quat rotation{};
    Vec3 velocity{};
    f32 health{100.0f};
    f32 max_health{100.0f};
    f32 magic_gauge{100.0f};
    CerezaState state{CerezaState::IDLE};
    u32 flags{0};
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] bool cereza_is_holding_cheshire(const CerezaEntity& entity) noexcept;
[[nodiscard]] bool cereza_can_cast_magic(const CerezaEntity& entity, f32 cost) noexcept;
void cereza_apply_damage(CerezaEntity& entity, f32 amount) noexcept;
void cereza_restore_health(CerezaEntity& entity, f32 amount) noexcept;
void cereza_consume_magic(CerezaEntity& entity, f32 amount) noexcept;
void cereza_set_state(CerezaEntity& entity, CerezaState new_state) noexcept;

} // namespace sdk
} // namespace cereza
