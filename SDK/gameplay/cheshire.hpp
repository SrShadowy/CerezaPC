#pragma once
#include <cstdint>
#include "../core/types.hpp"
#include "../core/memory.hpp"

namespace cereza::cheshire {

enum class ElementType : u32 {
    NORMAL = 0,
    WOOD   = 1,
    IGNIS  = 2,
    WATER  = 3,
    STONE  = 4
};

enum class CheshireMode : u32 {
    HUG_MODE = 0, // Como boneco de pelúcia nos braços da Cereza
    DEMON_MODE,   // Forma livre de combate demoníaco
    ELEMENTAL_SKILL,
    CHARGING,
    UNLEASHED
};

struct CheshireEntity {
    Vec3 position{};
    Quat rotation{};
    Vec3 velocity{};
    f32 stamina{100.0f};
    f32 max_stamina{100.0f};
    ElementType element{ElementType::NORMAL};
    CheshireMode mode{CheshireMode::HUG_MODE};
    u32 elemental_charge{0};
};

inline constexpr u64 CHESHIRE_BEHAVIOR_STR_OFFSET = 0x19bb9e9ULL;

[[nodiscard]] inline bool is_demon_active(const CheshireEntity& c) noexcept {
    return c.mode != CheshireMode::HUG_MODE;
}

} // namespace cereza::cheshire
