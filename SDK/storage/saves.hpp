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

// Resumo de um arquivo SlotData_N.dat lido no host (nao e memoria guest).
struct SaveSlotSummary {
    u32 slot_index{0};
    u32 file_size{0};
    char area_name[32]{};
    f32 play_time_seconds{0.0f};
    u32 chapter{0};
    bool is_valid{false};
    u8 reserved[3]{};
};

struct SaveLibrarySnapshot {
    u32 slot_count{0};
    u64 total_play_seconds{0};
    u32 reserved{0};
};

namespace sdk {

// Assinaturas de funções livres no namespace cereza::sdk
[[nodiscard]] std::string storage_get_slot_path(u32 slot_index);
[[nodiscard]] bool storage_validate_slot_metadata(const SaveSlotMetadata& meta) noexcept;
void storage_reset_slot_metadata(SaveSlotMetadata& meta) noexcept;

// Leitura da biblioteca de saves em userdata/save/. Nao exige o jogo aberto.
[[nodiscard]] u32 storage_count_slots(const char* save_dir) noexcept;
[[nodiscard]] bool storage_read_slot_summary(const char* save_dir, u32 slot_index,
                                             SaveSlotSummary& out) noexcept;
[[nodiscard]] SaveLibrarySnapshot storage_read_library(const char* save_dir) noexcept;

} // namespace sdk
} // namespace cereza
