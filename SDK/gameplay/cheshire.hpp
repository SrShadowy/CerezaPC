#pragma once
#include <cstdint>
#include "../core/types.hpp"

namespace cereza {

enum class ElementType : u32 {
    NORMAL = 0,
    WOOD   = 1,
    IGNIS  = 2,
    WATER  = 3,
    STONE  = 4
};

enum class CheshireMode : u32 {
    HUG_MODE = 0,
    DEMON_MODE,
    ELEMENTAL_SKILL,
    CHARGING,
    UNLEASHED
};

struct alignas(16) CheshireEntity {
    Vec3 position{};
    Quat rotation{};
    Vec3 velocity{};
    f32 stamina{100.0f};
    f32 max_stamina{100.0f};
    ElementType element{ElementType::NORMAL};
    CheshireMode mode{CheshireMode::HUG_MODE};
    u32 elemental_charge{0};
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] bool cheshire_is_demon_active(const CheshireEntity& entity) noexcept;
[[nodiscard]] bool cheshire_can_use_elemental_skill(const CheshireEntity& entity) noexcept;
[[nodiscard]] const char* cheshire_element_name(ElementType elem) noexcept;
void cheshire_set_mode(CheshireEntity& entity, CheshireMode mode) noexcept;
void cheshire_switch_element(CheshireEntity& entity, ElementType new_elem) noexcept;
void cheshire_consume_stamina(CheshireEntity& entity, f32 cost) noexcept;
void cheshire_restore_stamina(CheshireEntity& entity, f32 amount) noexcept;

} // namespace sdk
} // namespace cereza
