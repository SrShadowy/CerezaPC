#include "../../SDK/storage/saves.hpp"
#include <cstdio>
#include <cstring>

namespace cereza::sdk {

namespace {

// Layout do SlotData_N.dat observado nas rotas locais (docs/sdk_game_state_analysis.md, secao 2.1).
// Nao e endereco guest: e o formato do arquivo de save no host.
constexpr long   SLOT_AREA_NAME_OFF  = 0x8DC;
constexpr size_t SLOT_AREA_NAME_CAP  = 32;
constexpr u32    MAX_SLOTS           = 32;
constexpr size_t MAX_PATH_CHARS       = 512;

void slot_path(char (&out)[MAX_PATH_CHARS], const char* save_dir, u32 slot_index) noexcept {
    std::snprintf(out, MAX_PATH_CHARS, "%s/SlotData_%u.dat", save_dir, slot_index);
}

bool printable_area_name(const char* text) noexcept {
    if (text[0] == '\0') {
        return false;
    }
    for (size_t i = 0; i < SLOT_AREA_NAME_CAP && text[i] != '\0'; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c > 0x7E) {
            return false;
        }
    }
    return true;
}

} // namespace

u32 storage_count_slots(const char* save_dir) noexcept {
    if (save_dir == nullptr || save_dir[0] == '\0') {
        return 0;
    }
    u32 count = 0;
    char path[MAX_PATH_CHARS]{};
    for (u32 i = 0; i < MAX_SLOTS; ++i) {
        slot_path(path, save_dir, i);
        std::FILE* file = std::fopen(path, "rb");
        if (file == nullptr) {
            continue;
        }
        std::fclose(file);
        ++count;
    }
    return count;
}

bool storage_read_slot_summary(const char* save_dir, u32 slot_index, SaveSlotSummary& out) noexcept {
    out = SaveSlotSummary{};
    out.slot_index = slot_index;
    if (save_dir == nullptr || save_dir[0] == '\0' || slot_index >= MAX_SLOTS) {
        return false;
    }

    char path[MAX_PATH_CHARS]{};
    slot_path(path, save_dir, slot_index);
    std::FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
        return false;
    }

    if (std::fseek(file, 0, SEEK_END) != 0) {
        std::fclose(file);
        return false;
    }
    const long size = std::ftell(file);
    if (size < 0 || static_cast<u64>(size) < static_cast<u64>(SLOT_AREA_NAME_OFF) + 1u) {
        std::fclose(file);
        return false;
    }
    out.file_size = static_cast<u32>(size);

    if (std::fseek(file, SLOT_AREA_NAME_OFF, SEEK_SET) != 0) {
        std::fclose(file);
        return false;
    }
    char area[SLOT_AREA_NAME_CAP]{};
    const size_t read = std::fread(area, 1, SLOT_AREA_NAME_CAP - 1, file);
    std::fclose(file);
    area[read] = '\0';

    if (!printable_area_name(area)) {
        return false;
    }
    std::memcpy(out.area_name, area, SLOT_AREA_NAME_CAP);
    out.is_valid = true;

    // shortcut: capitulo e horas totais ainda nao tem offset validado no arquivo; quando
    // forem descobertos por diff empirico, preencher aqui (ou via runtime_capture do
    // endereco PLAY_TIME, src/sdk/runtime.cpp).
    return true;
}

SaveLibrarySnapshot storage_read_library(const char* save_dir) noexcept {
    SaveLibrarySnapshot library{};
    for (u32 i = 0; i < MAX_SLOTS; ++i) {
        SaveSlotSummary summary{};
        if (!storage_read_slot_summary(save_dir, i, summary)) {
            continue;
        }
        ++library.slot_count;
        library.total_play_seconds += static_cast<u64>(summary.play_time_seconds);
    }
    return library;
}

} // namespace cereza::sdk
