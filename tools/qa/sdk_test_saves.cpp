#include "sdk_test_modules.hpp"
#include "../../SDK/cereza_sdk.hpp"
#include "../../SDK/cereza_sdk_c.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>

namespace cereza::qa {
namespace {

static_assert(sizeof(cereza::SaveSlotSummary) == 52, "SaveSlotSummary deve ser POD de 52 bytes");
static_assert(sizeof(cereza::SaveLibrarySnapshot) == 24, "SaveLibrarySnapshot deve ser POD de 24 bytes");

constexpr size_t SLOT_FILE_SIZE = 27440;
constexpr size_t AREA_NAME_OFF = 0x8DC;

void write_synthetic_slot(const std::filesystem::path& dir, cereza::u32 slot, const char* area) {
    char name[64]{};
    std::snprintf(name, sizeof name, "SlotData_%u.dat", slot);
    std::FILE* file = std::fopen((dir / name).string().c_str(), "wb");
    assert(file != nullptr);

    char buffer[SLOT_FILE_SIZE]{};
    std::memcpy(buffer + AREA_NAME_OFF, area, std::strlen(area) + 1);
    assert(std::fwrite(buffer, 1, sizeof buffer, file) == sizeof buffer);
    std::fclose(file);
}

void test_existing_storage_api() {
    assert(cereza::sdk::storage_get_slot_path(3) == "SAVE:/SlotData_3");
    cereza::SaveSlotMetadata meta{};
    assert(!cereza::sdk::storage_validate_slot_metadata(meta));
    meta.is_valid = true;
    meta.chapter = 13;
    assert(cereza::sdk::storage_validate_slot_metadata(meta));
    cereza::sdk::storage_reset_slot_metadata(meta);
    assert(!meta.is_valid && meta.chapter == 0);
}

void test_save_library() {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "cereza_sdk_qa_saves";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    write_synthetic_slot(dir, 0, "START");
    write_synthetic_slot(dir, 5, "TO_FOREST_QA");
    const std::string path = dir.string();

    assert(cereza::sdk::storage_count_slots(path.c_str()) == 2);
    assert(cereza::sdk::storage_count_slots(nullptr) == 0);
    assert(cereza::sdk::storage_count_slots("") == 0);

    cereza::SaveSlotSummary summary{};
    assert(cereza::sdk::storage_read_slot_summary(path.c_str(), 5, summary));
    assert(summary.is_valid);
    assert(summary.slot_index == 5);
    assert(summary.file_size == SLOT_FILE_SIZE);
    assert(std::strcmp(summary.area_name, "TO_FOREST_QA") == 0);
    assert(summary.play_time_seconds == 0.0f);   // shortcut: campo ainda nao mapeado
    assert(!cereza::sdk::storage_read_slot_summary(path.c_str(), 1, summary));

    const cereza::SaveLibrarySnapshot library = cereza::sdk::storage_read_library(path.c_str());
    assert(library.slot_count == 2);
    assert(library.total_play_seconds == 0);

    char area[32]{};
    assert(cereza_sdk_save_count(path.c_str()) == 2);
    assert(cereza_sdk_save_area_name(path.c_str(), 0, area, sizeof area) == 1);
    assert(std::strcmp(area, "START") == 0);
    assert(cereza_sdk_save_area_name(path.c_str(), 9, area, sizeof area) == 0);
    assert(cereza_sdk_save_area_name(path.c_str(), 0, nullptr, sizeof area) == 0);

    std::filesystem::remove_all(dir);
}

} // namespace

void run_saves_tests() {
    test_existing_storage_api();
    test_save_library();
    std::cout << "  ✅ Biblioteca de saves: enumeração, nome do mapa e ponte C validados.\n";
}

} // namespace cereza::qa
