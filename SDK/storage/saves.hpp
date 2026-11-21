#pragma once
#include <cstdint>
#include <string>
#include "../core/types.hpp"

namespace cereza {

struct SaveSlotMetadata {
    u32 slot_index{0};
    u64 timestamp{0};
    u32 chapter{0};
    f32 play_time_seconds{0.0f};
    bool is_valid{false};
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] std::string storage_get_slot_path(u32 slot_index);
[[nodiscard]] bool storage_validate_slot_metadata(const SaveSlotMetadata& meta) noexcept;
void storage_reset_slot_metadata(SaveSlotMetadata& meta) noexcept;

} // namespace sdk
} // namespace cereza
