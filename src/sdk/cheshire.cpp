#include "../../SDK/gameplay/cheshire.hpp"
#include "offsets.hpp"
#include <algorithm>

namespace cereza::sdk {

bool cheshire_is_demon_active(const CheshireEntity& entity) noexcept {
    return entity.mode != CheshireMode::HUG_MODE;
}

bool cheshire_can_use_elemental_skill(const CheshireEntity& entity) noexcept {
    return cheshire_is_demon_active(entity) &&
           (entity.element != ElementType::NORMAL) &&
           (entity.stamina >= 20.0f);
}

const char* cheshire_element_name(ElementType elem) noexcept {
    switch (elem) {
        case ElementType::NORMAL: return "Normal";
        case ElementType::WOOD:   return "Wood";
        case ElementType::IGNIS:  return "Ignis";
        case ElementType::WATER:  return "Water";
        case ElementType::STONE:  return "Stone";
    }
    return "Unknown";
}

void cheshire_set_mode(CheshireEntity& entity, CheshireMode mode) noexcept {
    entity.mode = mode;
}

void cheshire_switch_element(CheshireEntity& entity, ElementType new_elem) noexcept {
    entity.element = new_elem;
}

void cheshire_consume_stamina(CheshireEntity& entity, f32 cost) noexcept {
    entity.stamina = std::max(0.0f, entity.stamina - cost);
}

void cheshire_restore_stamina(CheshireEntity& entity, f32 amount) noexcept {
    entity.stamina = std::min(entity.max_stamina, entity.stamina + amount);
}

} // namespace cereza::sdk
