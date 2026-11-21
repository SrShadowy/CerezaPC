#include "../../SDK/storage/saves.hpp"
#include "offsets.hpp"

namespace cereza::sdk {

static constexpr const char* PATH_SLOTDATA_PREFIX = "SAVE:/SlotData_";

std::string storage_get_slot_path(u32 slot_index) {
    return std::string(PATH_SLOTDATA_PREFIX) + std::to_string(slot_index);
}

bool storage_validate_slot_metadata(const SaveSlotMetadata& meta) noexcept {
    if (!meta.is_valid) {
        return false;
    }
    // Prólogo (0) e capítulos de 1 a 13
    constexpr u32 MAX_CHAPTER = 13;
    return (meta.chapter <= MAX_CHAPTER) && (meta.play_time_seconds >= 0.0f);
}

void storage_reset_slot_metadata(SaveSlotMetadata& meta) noexcept {
    meta = SaveSlotMetadata{};
}

} // namespace cereza::sdk
