#include "../../SDK/gameplay/cereza.hpp"
#include "offsets.hpp"
#include <algorithm>

namespace cereza::sdk {

bool cereza_is_holding_cheshire(const CerezaEntity& entity) noexcept {
    return entity.state == CerezaState::HOLDING_CHESHIRE;
}

bool cereza_can_cast_magic(const CerezaEntity& entity, f32 cost) noexcept {
    return (entity.magic_gauge >= cost) && (entity.state != CerezaState::HURT);
}

void cereza_apply_damage(CerezaEntity& entity, f32 amount) noexcept {
    entity.health = std::max(0.0f, entity.health - amount);
    if (entity.health <= 0.0f) {
        entity.state = CerezaState::HURT;
    }
}

void cereza_restore_health(CerezaEntity& entity, f32 amount) noexcept {
    entity.health = std::min(entity.max_health, entity.health + amount);
}

void cereza_consume_magic(CerezaEntity& entity, f32 amount) noexcept {
    entity.magic_gauge = std::max(0.0f, entity.magic_gauge - amount);
}

void cereza_set_state(CerezaEntity& entity, CerezaState new_state) noexcept {
    entity.state = new_state;
}

} // namespace cereza::sdk
